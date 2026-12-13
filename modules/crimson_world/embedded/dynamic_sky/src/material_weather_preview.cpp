#include "surface_materials.hpp"

#include "surface_weather.hpp"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {
namespace {

using Preview = SkyMaterialWeatherPreviewNative;
using WindBinding = SkyMaterialWeatherBindingNative;
const char *PARAMETER = "dynamic_sky_weather";
const char *PARAMETER_PROPERTY = "instance_shader_parameters/dynamic_sky_weather";
const char *MARKER = "dynamic_sky_weather_enabled";

struct SnowTexture {
	const char *parameter;
	const char *path;
};

constexpr SnowTexture SNOW_TEXTURES[] = {
	{ "dynamic_sky_snow_albedo", "res://addons/dynamic_sky/surfaces/textures/snowpack_A.webp" },
	{ "dynamic_sky_snow_normal", "res://addons/dynamic_sky/surfaces/textures/snowpack_N.webp" },
	{ "dynamic_sky_snow_orm", "res://addons/dynamic_sky/surfaces/textures/snowpack_ORM.webp" },
};

} // namespace

void Preview::_bind_methods() {
	ClassDB::bind_method(D_METHOD("apply", "scene_root", "world", "profile", "base_temperature", "settings", "hour", "sun_elevation"),
			&Preview::apply, DEFVAL(12.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("clear"), &Preview::clear);
	ClassDB::bind_method(D_METHOD("apply_time", "hour"), &Preview::apply_time);
}

Preview::SkyMaterialWeatherPreviewNative() {
	standard_slots.instantiate();
}

Preview::~SkyMaterialWeatherPreviewNative() {
	clear();
}

void Preview::apply(Node *p_scene, const Ref<World3D> &p_world, const Ref<Resource> &p_profile, double p_temperature,
		const Ref<Resource> &p_settings, double p_hour, double p_sun_elevation) {
	if (!p_scene) {
		clear();
		return;
	}
	Vector4 state;
	if (p_profile.is_valid() && p_settings.is_valid() && bool(p_settings->get("enabled"))) {
		const Vector2 wind = p_profile->get("wind");
		const Vector2 rates = SkySurfaceStateNative::sample_rates(p_settings.ptr(), p_sun_elevation, p_profile->get("cloud_coverage"), wind.length());
		state = SkySurfaceStateNative::sample_preview(p_profile.ptr(), p_temperature, p_settings.ptr(), rates);
	}
	const bool has_preview_weather = state != Vector4();
	Array geometries = p_scene->find_children("*", "GeometryInstance3D", true, false);
	if (Object::cast_to<GeometryInstance3D>(p_scene)) {
		geometries.push_back(p_scene);
	}
	Dictionary compatible_shaders;
	HashMap<uint64_t, Vector4> next_values;
	HashSet<uint64_t> wind_seen;
	Dictionary visited;
	const Ref<Resource> catalog = p_settings.is_valid() ? Ref<Resource>(p_settings->call("get_deposit_catalog")) : Ref<Resource>();
	RenderingServer *server = RenderingServer::get_singleton();
	for (int index = 0; index < geometries.size(); ++index) {
		Object *object = geometries[index];
		GeometryInstance3D *geometry = Object::cast_to<GeometryInstance3D>(object);
		if (!geometry || geometry->get_world_3d() != p_world) {
			continue;
		}
		const uint64_t id = geometry->get_instance_id();
		visited[int64_t(id)] = true;
		standard_slots->refresh(geometry, catalog, has_preview_weather, p_hour);
		const TypedArray<Material> materials = WindBinding::get_materials(geometry);
		for (int material_index = 0; material_index < materials.size(); ++material_index) {
			const Ref<ShaderMaterial> material = materials[material_index];
			if (WindBinding::has_foliage_wind(material)) {
				const int mode = WindBinding::get_tree_wind_mode(geometry);
				WindEntry *entry = wind_entries.getptr(id);
				if (!entry || entry->mode != mode) {
					wind_entries[id].mode = mode;
					wind_seconds = 0.0;
				}
				wind_seen.insert(id);
				break;
			}
		}
		if (!has_preview_weather || !SkySurfaceStateNative::can_preview(geometry, PARAMETER_PROPERTY, false) || !collect_weather_shaders(materials, compatible_shaders)) {
			continue;
		}
		const Vector4 current = geometry->get_instance_shader_parameter(PARAMETER);
		if (previous_values.has(id) && current == preview_value) {
			next_values.insert(id, previous_values[id]);
		} else if (current != state) {
			next_values.insert(id, current);
		}
		if (current != state) {
			server->instance_geometry_set_shader_parameter(geometry->get_instance(), PARAMETER, state);
		}
	}
	for (auto it = wind_entries.begin(); it != wind_entries.end();) {
		const uint64_t id = it->key;
		++it;
		if (!wind_seen.has(id)) {
			restore_wind(id);
		}
	}
	for (const auto &value : previous_values) {
		if (!next_values.has(value.key)) {
			restore_geometry(value.key);
		}
	}
	previous_values = next_values;
	preview_value = state;
	standard_slots->prune(visited);
	if (state.y <= 0.0) {
		clear_snow_defaults();
		return;
	}
	const Array previous_shaders = snow_shader_defaults.keys();
	for (int index = 0; index < previous_shaders.size(); ++index) {
		const Ref<Shader> shader = previous_shaders[index];
		if (!compatible_shaders.has(shader) || Dictionary(compatible_shaders[shader]).is_empty()) {
			clear_shader_defaults(shader);
		}
	}
	const Array used_shaders = compatible_shaders.keys();
	for (int index = 0; index < used_shaders.size(); ++index) {
		const Ref<Shader> shader = used_shaders[index];
		bind_snow_defaults(shader, compatible_shaders[shader]);
	}
}

void Preview::clear() {
	while (!wind_entries.is_empty()) {
		restore_wind(wind_entries.begin()->key);
	}
	wind_seconds = 0.0;
	for (const auto &value : previous_values) {
		restore_geometry(value.key);
	}
	previous_values.clear();
	clear_snow_defaults();
	standard_slots->clear();
}

void Preview::apply_time(double p_hour) {
	standard_slots->apply_time(p_hour);
}

void Preview::update_wind(Node3D *p_host, double p_delta) {
	if (wind_entries.is_empty() || !p_host || !p_host->is_inside_tree()) {
		return;
	}
	wind_seconds -= MAX(p_delta, 0.0);
	if (wind_seconds > 0.0) {
		return;
	}
	wind_seconds = WindBinding::get_wind_update_period(p_host);
	const Ref<World3D> world = p_host->get_world_3d();
	for (auto it = wind_entries.begin(); it != wind_entries.end();) {
		const uint64_t id = it->key;
		WindEntry &entry = it->value;
		++it;
		auto *geometry = Object::cast_to<GeometryInstance3D>(ObjectDB::get_instance(ObjectID(id)));
		if (!geometry || !geometry->is_inside_tree() || geometry->get_world_3d() != world) {
			restore_wind(id);
			continue;
		}
		const Vector3 velocity = entry.mode == WindBinding::RIGID_WOOD ? Vector3() : WindBinding::sample_foliage_wind(p_host, geometry, entry.mode);
		set_preview_parameter(geometry, WindBinding::TREE_WIND_PARAMETER, entry.mode, entry.classification);
		set_preview_parameter(geometry, WindBinding::WIND_VELOCITY_PARAMETER, velocity, entry.velocity);
	}
}

void Preview::set_preview_parameter(GeometryInstance3D *p_geometry, const StringName &p_name, const Variant &p_value, InstanceOverride &r_override) {
	const Variant current = p_geometry->get_instance_shader_parameter(p_name);
	if (current == p_value) {
		return;
	}
	if (!r_override.active || current != r_override.applied) {
		r_override.previous = current;
		r_override.active = true;
	}
	r_override.applied = p_value;
	// Preview state belongs to RenderingServer, outside the node's saved parameters.
	RenderingServer::get_singleton()->instance_geometry_set_shader_parameter(p_geometry->get_instance(), p_name, p_value);
}

void Preview::restore_preview_parameter(GeometryInstance3D *p_geometry, const StringName &p_name, const InstanceOverride &p_override) {
	if (p_override.active && p_geometry->get_instance_shader_parameter(p_name) == p_override.applied) {
		RenderingServer::get_singleton()->instance_geometry_set_shader_parameter(p_geometry->get_instance(), p_name, p_override.previous);
	}
}

void Preview::restore_wind(uint64_t p_id) {
	if (auto *geometry = Object::cast_to<GeometryInstance3D>(ObjectDB::get_instance(ObjectID(p_id)))) {
		const WindEntry &entry = wind_entries[p_id];
		restore_preview_parameter(geometry, WindBinding::TREE_WIND_PARAMETER, entry.classification);
		restore_preview_parameter(geometry, WindBinding::WIND_VELOCITY_PARAMETER, entry.velocity);
	}
	wind_entries.erase(p_id);
}

void Preview::restore_geometry(uint64_t p_id) {
	GeometryInstance3D *geometry = Object::cast_to<GeometryInstance3D>(ObjectDB::get_instance(ObjectID(p_id)));
	if (!SkySurfaceStateNative::can_preview(geometry, PARAMETER_PROPERTY, true)) {
		return;
	}
	if (geometry->get_instance_shader_parameter(PARAMETER) == Variant(preview_value)) {
		RenderingServer::get_singleton()->instance_geometry_set_shader_parameter(geometry->get_instance(), PARAMETER, previous_values[p_id]);
	}
}

bool Preview::collect_weather_shaders(const TypedArray<Material> &p_materials, Dictionary &r_compatible) {
	bool uses_weather = false;
	for (int index = 0; index < p_materials.size(); ++index) {
		const Ref<ShaderMaterial> material = p_materials[index];
		if (material.is_null() || material->get_shader_parameter(MARKER) == Variant(false)) {
			continue;
		}
		const Ref<Shader> shader = material->get_shader();
		if (shader.is_null()) {
			continue;
		}
		if (!r_compatible.has(shader)) {
			Dictionary uniforms;
			const Array declared = shader->get_shader_uniform_list();
			for (int uniform = 0; uniform < declared.size(); ++uniform) {
				const Dictionary parameter = declared[uniform];
				uniforms[parameter["name"]] = true;
			}
			r_compatible[shader] = uniforms.has(StringName(MARKER)) ? uniforms : Dictionary();
		}
		uses_weather = uses_weather || !Dictionary(r_compatible[shader]).is_empty();
	}
	return uses_weather;
}

void Preview::bind_snow_defaults(const Ref<Shader> &p_shader, const Dictionary &p_uniforms) {
	if (!p_uniforms.has(StringName(MARKER))) {
		return;
	}
	PackedStringArray injected = snow_shader_defaults.get(p_shader, PackedStringArray());
	RenderingServer *server = RenderingServer::get_singleton();
	const RID shader = p_shader->get_rid();
	for (const SnowTexture &item : SNOW_TEXTURES) {
		const StringName parameter(item.parameter);
		if (!p_uniforms.has(parameter) || server->shader_get_default_texture_parameter(shader, parameter).is_valid()) {
			continue;
		}
		if (!snow_textures.has(parameter)) {
			snow_textures[parameter] = ResourceLoader::get_singleton()->load(item.path);
		}
		const Ref<Texture2D> texture = snow_textures[parameter];
		if (texture.is_valid()) {
			server->shader_set_default_texture_parameter(shader, parameter, texture->get_rid());
			if (!injected.has(item.parameter)) {
				injected.append(item.parameter);
			}
		}
	}
	if (!injected.is_empty()) {
		snow_shader_defaults[p_shader] = injected;
	}
}

void Preview::clear_snow_defaults() {
	const Array shaders = snow_shader_defaults.keys();
	for (int index = 0; index < shaders.size(); ++index) {
		clear_shader_defaults(shaders[index]);
	}
}

void Preview::clear_shader_defaults(const Ref<Shader> &p_shader) {
	RenderingServer *server = RenderingServer::get_singleton();
	const RID shader = p_shader->get_rid();
	const PackedStringArray names = snow_shader_defaults[p_shader];
	for (int index = 0; index < names.size(); ++index) {
		const StringName parameter = names[index];
		const Ref<Texture2D> texture = snow_textures[parameter];
		if (texture.is_valid() && p_shader->get_default_texture_parameter(parameter).is_null() &&
				server->shader_get_default_texture_parameter(shader, parameter) == texture->get_rid()) {
			server->shader_set_default_texture_parameter(shader, parameter, RID());
		}
	}
	snow_shader_defaults.erase(p_shader);
}

} // namespace dynamic_sky
