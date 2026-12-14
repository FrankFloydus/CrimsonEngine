#include "surface_weather.hpp"

#include "surface_resources.hpp"
#include "weather_resources.hpp"
#include "weather_state.hpp"

#include <vector>

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr const char *weather_uniform = "dynamic_sky_weather";
constexpr const char *weather_property = "instance_shader_parameters/dynamic_sky_weather";
constexpr const char *weather_marker = "dynamic_sky_weather_enabled";
constexpr const char *terrain_source = "crimson_terrain_weather_source";
constexpr const char *wind_marker = "dynamic_sky_material_foliage";
constexpr const char *tree_wind_marker = "_crimson_catalogue_tree_wind";
constexpr double wind_limit = 35.0;
constexpr double material_refresh_interval = 0.5;
constexpr int64_t max_material_refreshes_per_frame = 32;

constexpr const char *snow_textures[][2] = {
	{ "dynamic_sky_snow_albedo", "res://addons/dynamic_sky/surfaces/textures/snowpack_A.webp" },
	{ "dynamic_sky_snow_normal", "res://addons/dynamic_sky/surfaces/textures/snowpack_N.webp" },
	{ "dynamic_sky_snow_orm", "res://addons/dynamic_sky/surfaces/textures/snowpack_ORM.webp" },
};

template <typename T>
T *resolve(uint64_t id) {
	return Object::cast_to<T>(ObjectDB::get_instance(id));
}

Vector3 geometry_position(GeometryInstance3D *geometry) {
	return geometry->get_global_transform().xform(geometry->get_aabb().get_center());
}

bool in_world(GeometryInstance3D *geometry, Node3D *host) {
	return geometry && host && geometry->is_inside_tree() && host->is_inside_tree() && geometry->get_world_3d() == host->get_world_3d();
}

void disconnect_if_connected(Object *object, const StringName &signal, const Callable &callable) {
	if (object->is_connected(signal, callable)) {
		object->disconnect(signal, callable);
	}
}
} // namespace

int SkyMaterialWeatherBindingNative::get_tree_wind_mode(GeometryInstance3D *geometry) {
	const StringName marker(tree_wind_marker);
	if (geometry->has_meta(marker)) {
		const int mode = geometry->get_meta(marker);
		return mode >= GENERIC_WIND && mode <= PALM_CROWN ? mode : GENERIC_WIND;
	}
	const Dictionary geometry_extras = geometry->get_meta("extras", Dictionary());
	const String role = geometry_extras.get("role", "");
	if (role != "bark" && role != "foliage" && role != "accents" && role != "seeds") {
		return GENERIC_WIND;
	}
	for (const Node *node = geometry->get_parent(); node; node = node->get_parent()) {
		const Dictionary profile = node->get_meta("extras", Dictionary());
		if (profile.has("category")) {
			if (String(profile["category"]) == "trees") {
				const String preset = profile.get("preset", "");
				if (preset == "palm" || preset == "latan-fan-palm" || preset == "white-elephant-fan-palm") {
					return role == "bark" ? PALM_TRUNK : PALM_CROWN;
				}
				return role == "bark" ? RIGID_WOOD : FLEXIBLE_CROWN;
			}
			return GENERIC_WIND;
		}
	}
	return GENERIC_WIND;
}

bool SkyMaterialWeatherBindingNative::has_foliage_wind(const Ref<ShaderMaterial> &material) {
	if (material.is_null() || material->get_shader().is_null()) {
		return false;
	}
	Variant settings = material->get_shader_parameter(wind_marker);
	if (settings.get_type() == Variant::NIL) {
		settings = RenderingServer::get_singleton()->shader_get_parameter_default(material->get_shader()->get_rid(), wind_marker);
	}
	if (settings.get_type() != Variant::VECTOR4) {
		return false;
	}
	const Vector4 vector = settings;
	return vector.y != 0.0 && vector.z > 0.0;
}

Vector3 SkyMaterialWeatherBindingNative::sample_foliage_wind(Node3D *host, GeometryInstance3D *geometry, int mode) {
	// Palm parts share a tree pivot or foliage batch origin. Their separate AABBs must not give them different gusts.
	const bool palm = mode == PALM_TRUNK || mode == PALM_CROWN;
	const Vector3 position = palm ? geometry->get_global_position() : geometry_position(geometry);
	return Vector3(host->call("get_directional_wind_at", position)).limit_length(wind_limit);
}

double SkyMaterialWeatherBindingNative::get_wind_update_period(Node3D *host) {
	const Ref<Resource> settings = host->get("wind_settings");
	return settings.is_valid() ? double(settings->get("directional_source_update_period")) : 0.0;
}

void SkyMaterialWeatherBindingNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bind", "host"), &SkyMaterialWeatherBindingNative::bind);
	ClassDB::bind_method(D_METHOD("unbind"), &SkyMaterialWeatherBindingNative::unbind);
	ClassDB::bind_method(D_METHOD("apply", "weather", "delta", "base_temperature", "settings", "active", "preserve_radial_cloud_coverage", "hour", "sun_elevation"),
			&SkyMaterialWeatherBindingNative::apply, DEFVAL(true), DEFVAL(false), DEFVAL(12.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("uses_radial_coating", "geometry"), &SkyMaterialWeatherBindingNative::uses_radial_coating);
	ClassDB::bind_method(D_METHOD("get_rain_contact_receivers"), &SkyMaterialWeatherBindingNative::get_rain_contact_receivers);
	ClassDB::bind_static_method("SkyMaterialWeatherBindingNative", D_METHOD("get_materials", "geometry"), &SkyMaterialWeatherBindingNative::get_materials);
}

void SkyMaterialWeatherBindingNative::bind(Node3D *host) {
	unbind();
	if (!host || !host->is_inside_tree()) {
		return;
	}
	if (radial_field.is_null()) {
		radial_field.instantiate();
	}
	if (standard_slots.is_null()) {
		standard_slots.instantiate();
	}
	SceneTree *tree = host->get_tree();
	host_id = ObjectID(host->get_instance_id());
	tree_id = ObjectID(tree->get_instance_id());
	tree->connect("node_added", callable_mp(this, &SkyMaterialWeatherBindingNative::node_added));
	tree->connect("node_removed", callable_mp(this, &SkyMaterialWeatherBindingNative::node_removed));
	watch_branch(tree->get_root());
}

void SkyMaterialWeatherBindingNative::unbind() {
	if (radial_field.is_valid()) {
		radial_field->clear();
	}
	restore_surfaces();
	while (!wind_surfaces.empty()) {
		release_wind(*wind_surfaces.begin());
	}
	while (!tree_wind_modes.empty()) {
		const uint64_t id = tree_wind_modes.begin()->first;
		set_tree_wind_mode(resolve<GeometryInstance3D>(id), id, GENERIC_WIND);
	}
	wind_seconds = 0.0;
	if (standard_slots.is_valid()) {
		standard_slots->clear();
	}
	deposit_catalog.unref();
	const Array ids = watched.keys();
	for (int64_t index = 0; index < ids.size(); ++index) {
		const int64_t id = ids[index];
		if (auto *geometry = resolve<GeometryInstance3D>(id)) {
			disconnect_if_connected(geometry, "property_list_changed", callable_mp(this, &SkyMaterialWeatherBindingNative::refresh_geometry).bind(id));
		}
	}
	watched.clear();
	refresh_order.clear();
	for (const auto &entry : shaders) {
		if (auto *shader = resolve<Shader>(entry.first)) {
			disconnect_if_connected(shader, "changed", callable_mp(this, &SkyMaterialWeatherBindingNative::shader_changed).bind(int64_t(entry.first)));
		}
	}
	shaders.clear();
	if (auto *tree = resolve<SceneTree>(tree_id)) {
		disconnect_if_connected(tree, "node_added", callable_mp(this, &SkyMaterialWeatherBindingNative::node_added));
		disconnect_if_connected(tree, "node_removed", callable_mp(this, &SkyMaterialWeatherBindingNative::node_removed));
	}
	tree_id = ObjectID();
	host_id = ObjectID();
	enabled = false;
	allow_standard_weather = false;
	refresh_cursor = 0;
	refresh_credit = 0.0;
	rain_receivers.clear();
	rain_receivers_dirty = true;
}

void SkyMaterialWeatherBindingNative::apply(const Ref<RefCounted> &weather, double delta, double base_temperature, const Ref<Resource> &settings,
		bool active, bool preserve_radial_cloud_coverage, double clock_hour, double sun_elevation) {
	const bool should_enable = settings.is_valid() && bool(settings->get("enabled"));
	const bool allow_materials = should_enable && active;
	const bool changed = should_enable != enabled || allow_materials != allow_standard_weather;
	enabled = should_enable;
	allow_standard_weather = allow_materials;
	deposit_catalog = settings.is_valid() ? Ref<Resource>(settings->call("get_deposit_catalog")) : Ref<Resource>();
	hour = clock_hour;
	if (changed && !enabled) {
		restore_surfaces();
	}
	Node3D *host = resolve<Node3D>(host_id);
	if (!host || !host->is_inside_tree()) {
		return;
	}
	refresh_geometry_batch(delta, changed);
	if (standard_slots.is_valid()) {
		standard_slots->apply_time(hour);
	}
	if (radial_field.is_valid() && weather.is_valid()) {
		radial_field->update(host, weather, watched, delta, allow_materials);
	}
	update_wind(host, delta);
	if (!allow_materials || weather.is_null()) {
		return;
	}
	const auto *native_weather = Object::cast_to<SkyWeatherStateNative>(weather.ptr());
	const auto *native_settings = Object::cast_to<DynamicSkyMaterialWeatherSettings>(settings.ptr());
	const double coating_exposure = settings->get("exposure");

	std::vector<uint64_t> ids;
	ids.reserve(surfaces.size());
	for (const auto &entry : surfaces) {
		ids.push_back(entry.first);
	}
	for (uint64_t id : ids) {
		auto entry = surfaces.find(id);
		if (entry == surfaces.end()) {
			continue;
		}
		auto *geometry = resolve<GeometryInstance3D>(id);
		if (!in_world(geometry, host)) {
			if (standard_slots.is_valid()) {
				standard_slots->release_geometry(id);
			}
			restore_surface(id);
			continue;
		}
		const Vector3 position = geometry_position(geometry);
		const Dictionary conditions = weather->call("sample_at", position, preserve_radial_cloud_coverage, true);
		if (conditions.is_empty()) {
			continue;
		}
		Dictionary accumulation = conditions;
		Vector2 precipitation = conditions.get(StringName("surface_precipitation"), Vector2(-1, -1));
		if (uses_radial_coating(geometry)) {
			accumulation = weather->call("sample_at", position, preserve_radial_cloud_coverage, true, true);
			precipitation = accumulation.get(StringName("surface_precipitation"), Vector2(accumulation[StringName("rain")], accumulation[StringName("snow")]));
		}
		const Vector2 wind = accumulation.get(StringName("wind"), Vector2());
		const double cloud_coverage = accumulation.get(StringName("cloud_coverage"), 0.0);
		const Vector2 rates = SkySurfaceStateNative::sample_rates(settings.ptr(), sun_elevation, cloud_coverage, wind.length());
		const Vector4 previous = entry->second.state;
		Vector3 coating(previous.x, previous.y, previous.z);
		if (!entry->second.has_starting_coating) {
			entry->second.has_starting_coating = true;
			if (native_weather && native_settings && native_settings->get_startup_coating_mode() != 0) {
				coating = SkySurfaceStateNative::get_starting_coating(*native_settings,
						native_weather->sample_starting_at(position), coating_exposure);
			}
		}
		const Vector4 next = SkySurfaceStateNative::calculate(coating,
				conditions[StringName("rain")], accumulation[StringName("snow")], accumulation[StringName("dust")], delta,
				base_temperature + double(accumulation[StringName("temperature_offset")]), settings.ptr(),
				accumulation.get(StringName("snow_coverage_limit"), 1.0), precipitation, accumulation.get(StringName("rain_dust_wash"), 1.0), rates);
		entry->second.state = next;
		if (geometry->get_instance_shader_parameter(weather_uniform) != Variant(next)) {
			geometry->set_instance_shader_parameter(weather_uniform, next);
		}
	}
}

bool SkyMaterialWeatherBindingNative::uses_radial_coating(GeometryInstance3D *geometry) const {
	return radial_field.is_valid() && radial_field->manages_accumulation(geometry);
}

TypedArray<MeshInstance3D> SkyMaterialWeatherBindingNative::get_rain_contact_receivers() {
	if (rain_receivers_dirty) {
		rain_receivers.clear();
		for (const auto &entry : surfaces) {
			if (auto *mesh = resolve<MeshInstance3D>(entry.first)) {
				rain_receivers.append(mesh);
			}
		}
		rain_receivers_dirty = false;
	}
	return rain_receivers;
}

void SkyMaterialWeatherBindingNative::watch_branch(Node *node) {
	if (Object::cast_to<GeometryInstance3D>(node)) {
		watch_geometry(node->get_instance_id());
	}
	const TypedArray<Node> children = node->get_children(true);
	for (int64_t index = 0; index < children.size(); ++index) {
		Object *child = children[index];
		if (Node *child_node = Object::cast_to<Node>(child)) {
			watch_branch(child_node);
		}
	}
}

void SkyMaterialWeatherBindingNative::node_added(Node *node) {
	if (Object::cast_to<GeometryInstance3D>(node)) {
		callable_mp(this, &SkyMaterialWeatherBindingNative::watch_geometry).call_deferred(int64_t(node->get_instance_id()));
	}
}

void SkyMaterialWeatherBindingNative::node_removed(Node *node) {
	const int64_t id = node->get_instance_id();
	if (!watched.has(id)) {
		return;
	}
	disconnect_if_connected(node, "property_list_changed", callable_mp(this, &SkyMaterialWeatherBindingNative::refresh_geometry).bind(id));
	watched.erase(id);
	restore_surface(id);
	set_tree_wind_mode(Object::cast_to<GeometryInstance3D>(node), id, GENERIC_WIND);
	release_wind(id);
	if (standard_slots.is_valid()) {
		standard_slots->release_geometry(id);
	}
}

void SkyMaterialWeatherBindingNative::watch_geometry(int64_t id) {
	auto *geometry = resolve<GeometryInstance3D>(id);
	if (!in_world(geometry, resolve<Node3D>(host_id)) || watched.has(id)) {
		return;
	}
	watched[id] = UtilityFunctions::weakref(geometry);
	geometry->connect("property_list_changed", callable_mp(this, &SkyMaterialWeatherBindingNative::refresh_geometry).bind(id));
	refresh_geometry(id);
}

void SkyMaterialWeatherBindingNative::refresh_geometry_batch(double delta, bool refresh_all) {
	int64_t checks;
	if (refresh_all) {
		refresh_order = watched.keys();
		refresh_cursor = 0;
		refresh_credit = 0.0;
		checks = refresh_order.size();
	} else if (!watched.is_empty()) {
		// Native material and mesh assignments can change without a signal.
		const double elapsed = delta > 0.0 ? delta : 0.0;
		const double requested = Math::min(refresh_credit + elapsed * watched.size() / material_refresh_interval,
				double(max_material_refreshes_per_frame));
		checks = int64_t(requested);
		refresh_credit = requested - checks;
		if (checks == 0) {
			return;
		}
		if (refresh_cursor >= refresh_order.size()) {
			refresh_order = watched.keys();
			refresh_cursor = 0;
		}
	} else {
		return;
	}

	const int64_t end = MIN(refresh_cursor + checks, refresh_order.size());
	while (refresh_cursor < end) {
		const int64_t id = refresh_order[refresh_cursor++];
		if (watched.has(id)) {
			refresh_geometry(id);
		}
	}
}

void SkyMaterialWeatherBindingNative::refresh_geometry(int64_t id) {
	auto *geometry = resolve<GeometryInstance3D>(id);
	if (!in_world(geometry, resolve<Node3D>(host_id))) {
		restore_surface(id);
		set_tree_wind_mode(geometry, id, GENERIC_WIND);
		release_wind(id);
		if (standard_slots.is_valid()) {
			standard_slots->release_geometry(id);
		}
		return;
	}
	if (refreshing.insert(id).second) {
		refresh_materials(geometry, id);
		refreshing.erase(id);
	}
}

void SkyMaterialWeatherBindingNative::refresh_materials(GeometryInstance3D *geometry, uint64_t id) {
	if (standard_slots.is_valid()) {
		standard_slots->refresh(geometry, deposit_catalog, allow_standard_weather, hour);
	}
	bool compatible = false;
	bool foliage_wind = false;
	const TypedArray<Material> materials = get_materials(geometry);
	for (int64_t index = 0; index < materials.size(); ++index) {
		const Ref<ShaderMaterial> material = materials[index];
		if (material.is_null() || material->get_shader().is_null()) {
			continue;
		}
		const Dictionary &uniforms = get_uniforms(material->get_shader());
		foliage_wind |= uniforms.has(StringName(wind_marker)) && has_foliage_wind(material);
		if (!enabled || !uniforms.has(StringName(weather_marker)) || material->get_shader_parameter(weather_marker) == Variant(false)) {
			continue;
		}
		compatible = true;
		// Shared weather includes on custom surfaces need the same textures as native materials.
		// Native wrappers already received the source material's overrides in MaterialBridge.
		if (material->has_meta(terrain_source) || (uniforms.has(StringName("dread_deposit_response")) &&
				!material->has_meta("_dread_native_deposits"))) {
			sync_terrain_deposits(material);
		}
		for (const auto &texture : snow_textures) {
			if (uniforms.has(StringName(texture[0])) && material->get_shader_parameter(texture[0]).get_type() == Variant::NIL) {
				material->set_shader_parameter(texture[0], ResourceLoader::get_singleton()->load(texture[1]));
			}
		}
	}
	const int mode = foliage_wind ? get_tree_wind_mode(geometry) : GENERIC_WIND;
	set_tree_wind_mode(geometry, id, mode);
	if (foliage_wind && mode != RIGID_WOOD) {
		if (wind_surfaces.insert(id).second) {
			wind_seconds = 0.0;
		}
	} else {
		release_wind(id);
	}
	if (compatible && surfaces.count(id) == 0) {
		SurfaceEntry entry;
		const TypedArray<Dictionary> properties = geometry->get_property_list();
		for (int64_t index = 0; index < properties.size(); ++index) {
			const Dictionary property = properties[index];
			if (StringName(property["name"]) == StringName(weather_property) && (int(property["usage"]) & PROPERTY_USAGE_STORAGE)) {
				entry.previous = geometry->get_instance_shader_parameter(weather_uniform);
				break;
			}
		}
		surfaces.emplace(id, entry);
		rain_receivers_dirty = true;
	} else if (!compatible) {
		restore_surface(id);
	}
}

void SkyMaterialWeatherBindingNative::set_tree_wind_mode(GeometryInstance3D *geometry, uint64_t id, int mode) {
	if (mode == GENERIC_WIND) {
		if (tree_wind_modes.erase(id) == 0 || !geometry) {
			return;
		}
	} else {
		auto [entry, added] = tree_wind_modes.try_emplace(id, mode);
		if (!added && entry->second == mode) {
			return;
		}
		entry->second = mode;
	}
	// This classification belongs to the rendered instance and stays out of the saved scene.
	RenderingServer::get_singleton()->instance_geometry_set_shader_parameter(geometry->get_instance(), TREE_WIND_PARAMETER, mode);
}

void SkyMaterialWeatherBindingNative::sync_terrain_deposits(const Ref<ShaderMaterial> &material) {
	if (deposit_catalog.is_null()) {
		return;
	}
	Ref<Resource> source = material;
	if (material->has_meta(terrain_source)) {
		source = material->get_meta(terrain_source);
	}
	const Dictionary parameters = SkyWeatherResourcesNative::apply_deposit_catalog(deposit_catalog, source);
	const Array keys = parameters.keys();
	for (int64_t index = 0; index < keys.size(); ++index) {
		const StringName parameter = keys[index];
		const Variant value = parameters[parameter];
		if (material->get_shader_parameter(parameter) != value) {
			material->set_shader_parameter(parameter, value);
		}
	}
}

void SkyMaterialWeatherBindingNative::update_wind(Node3D *host, double delta) {
	if (wind_surfaces.empty() || !host->has_method("get_directional_wind_at")) {
		return;
	}
	wind_seconds -= Math::max(delta, 0.0);
	if (wind_seconds > 0.0) {
		return;
	}
	wind_seconds = get_wind_update_period(host);
	const std::vector<uint64_t> ids(wind_surfaces.begin(), wind_surfaces.end());
	for (uint64_t id : ids) {
		auto *geometry = resolve<GeometryInstance3D>(id);
		if (!in_world(geometry, host)) {
			release_wind(id);
			continue;
		}
		const auto mode = tree_wind_modes.find(id);
		const Vector3 velocity = sample_foliage_wind(host, geometry, mode == tree_wind_modes.end() ? GENERIC_WIND : mode->second);
		if (geometry->get_instance_shader_parameter(WIND_VELOCITY_PARAMETER) != Variant(velocity)) {
			geometry->set_instance_shader_parameter(WIND_VELOCITY_PARAMETER, velocity);
		}
	}
}

void SkyMaterialWeatherBindingNative::release_wind(uint64_t id) {
	if (wind_surfaces.erase(id) == 0) {
		return;
	}
	if (auto *geometry = resolve<GeometryInstance3D>(id)) {
		geometry->set_instance_shader_parameter(WIND_VELOCITY_PARAMETER, Variant());
	}
}

const Dictionary &SkyMaterialWeatherBindingNative::get_uniforms(const Ref<Shader> &shader) {
	const uint64_t id = shader->get_instance_id();
	auto entry = shaders.try_emplace(id);
	if (entry.second) {
		shader->connect("changed", callable_mp(this, &SkyMaterialWeatherBindingNative::shader_changed).bind(int64_t(id)));
	}
	ShaderEntry &cached = entry.first->second;
	if (cached.dirty) {
		cached.uniforms.clear();
		const TypedArray<Dictionary> list = shader->get_shader_uniform_list();
		for (int64_t index = 0; index < list.size(); ++index) {
			const Dictionary property = list[index];
			cached.uniforms[property["name"]] = true;
		}
		cached.dirty = false;
	}
	return cached.uniforms;
}

void SkyMaterialWeatherBindingNative::shader_changed(int64_t id) {
	const auto cached = shaders.find(id);
	if (cached != shaders.end()) {
		cached->second.dirty = true;
	}
}

TypedArray<Material> SkyMaterialWeatherBindingNative::get_materials(GeometryInstance3D *geometry) {
	TypedArray<Material> materials;
	if (!geometry) {
		return materials;
	}
	const Array indices = SkyWeatherMaterialSlotNative::get_indices(geometry);
	for (int64_t index = 0; index < indices.size(); ++index) {
		const Ref<Material> material = SkyWeatherMaterialSlotNative::get_effective(geometry, indices[index]);
		if (material.is_valid()) {
			materials.append(material);
		}
	}
	MultiMeshInstance3D *multimesh = Object::cast_to<MultiMeshInstance3D>(geometry);
	if (multimesh != nullptr && geometry->get_material_override().is_null()) {
		materials.append_array(SkyStandardWeatherSlotsNative::get_multimesh_surface_materials(multimesh));
	}
	return materials;
}

void SkyMaterialWeatherBindingNative::restore_surface(uint64_t id) {
	const auto surface = surfaces.find(id);
	if (surface == surfaces.end()) {
		return;
	}
	const Variant previous = surface->second.previous;
	surfaces.erase(surface);
	rain_receivers_dirty = true;
	if (auto *geometry = resolve<GeometryInstance3D>(id)) {
		geometry->set_instance_shader_parameter(weather_uniform, previous);
	}
}

void SkyMaterialWeatherBindingNative::restore_surfaces() {
	while (!surfaces.empty()) {
		restore_surface(surfaces.begin()->first);
	}
}

} // namespace dynamic_sky
