#include "celestial.hpp"

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace dynamic_sky {

namespace {

// Matches DynamicSkyPlanet.MAX_LIGHT_SOURCES and the shader array size.
constexpr int MAX_LIGHT_SOURCES = 4;

// Linear sky luminance at 6 km, sampled uniformly by the Sun's world-up component.
constexpr std::array<Vector3, 17> DISTANT_SKY = {
	Vector3(0.02710001, 0.01953280, 0.02105530),
	Vector3(0.04663887, 0.05347705, 0.06939554),
	Vector3(0.05506566, 0.07673521, 0.11455893),
	Vector3(0.05929612, 0.09080406, 0.14613290),
	Vector3(0.06175932, 0.09978665, 0.16799263),
	Vector3(0.06335349, 0.10592018, 0.18370574),
	Vector3(0.06446411, 0.11034421, 0.19544580),
	Vector3(0.06528063, 0.11367664, 0.20451948),
	Vector3(0.06590520, 0.11627153, 0.21172377),
	Vector3(0.06639823, 0.11834818, 0.21757850),
	Vector3(0.06679699, 0.12004607, 0.22242454),
	Vector3(0.06712618, 0.12146010, 0.22650167),
	Vector3(0.06740249, 0.12265560, 0.22997814),
	Vector3(0.06763755, 0.12367880, 0.23297479),
	Vector3(0.06784011, 0.12456512, 0.23558684),
	Vector3(0.06801642, 0.12533999, 0.23788273),
	Vector3(0.06817130, 0.12602305, 0.23991589),
};

DirectionalLight3D *find_light(ObjectID p_id) {
	return Object::cast_to<DirectionalLight3D>(ObjectDB::get_instance(p_id));
}

void retire_light(ObjectID p_id) {
	DirectionalLight3D *light = find_light(p_id);
	if (light == nullptr || light->is_queued_for_deletion()) {
		return;
	}
	light->hide();
	light->set_name(String("Retired") + String(light->get_name()));
	light->queue_free();
}

} // namespace

void SkyPlanetLightingNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_sources", "sources"), &SkyPlanetLightingNative::set_sources);
	ClassDB::bind_method(D_METHOD("apply", "rig", "space_mode", "cloud_attenuation", "dust_attenuation"), &SkyPlanetLightingNative::apply);
	ClassDB::bind_method(D_METHOD("clear"), &SkyPlanetLightingNative::clear);
}

void SkyPlanetLightingNative::set_sources(const TypedArray<Dictionary> &p_sources) {
	sources = p_sources;
	dirty = true;
}

TypedDictionary<StringName, Variant> SkyPlanetLightingNative::apply(Node3D *p_rig, bool p_space_mode, double p_cloud_attenuation, double p_dust_attenuation) {
	ERR_FAIL_NULL_V(p_rig, weather_parameters);
	const Vector3 attenuation(double(p_space_mode), p_cloud_attenuation, p_dust_attenuation);
	if (!dirty && attenuation == last_attenuation) {
		return weather_parameters;
	}
	dirty = false;
	last_attenuation = attenuation;
	sync_lights(p_rig);
	weather_parameters.clear();

	PackedVector4Array directions;
	PackedVector4Array colors;
	for (size_t index = 0; index < lights.size(); ++index) {
		const Dictionary source = sources[index];
		const Ref<Resource> planet = source.get("planet", Variant());
		DirectionalLight3D *light = find_light(lights[index]);
		if (light == nullptr) {
			continue;
		}
		const Vector3 direction = source.get("direction", Vector3());
		if (planet.is_null() || direction.is_zero_approx()) {
			light->hide();
			continue;
		}
		const Vector3 up = std::abs(direction.y) > 0.99 ? Vector3(0, 0, -1) : Vector3(0, 1, 0);
		const Basis light_basis = Basis::looking_at(-direction, up);
		if (!light->get_global_basis().is_equal_approx(light_basis)) {
			light->set_global_basis(light_basis);
		}

		const double horizon = p_space_mode ? 1.0 : Math::smoothstep(0.0, 0.24, double(direction.y));
		const double incident_energy = double(planet->get("light_energy")) * horizon * p_dust_attenuation;
		const double weather_weight = p_space_mode ? 0.0 : double(planet->get("weather_lighting"));
		const Color light_color = planet->get("light_color");
		light->set_color(light_color);
		light->set_param(Light3D::PARAM_ENERGY, incident_energy * p_cloud_attenuation);
		light->set_shadow(planet->get("light_shadows_enabled"));
		light->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, weather_weight);
		light->set_visible(light->get_param(Light3D::PARAM_ENERGY) > 0.0);
		if (weather_weight <= 0.0 || incident_energy <= 0.0) {
			continue;
		}

		// Cloud cover dims the surface. The cloud itself still receives the incident light.
		const Color radiance = light_color.srgb_to_linear() * (incident_energy * weather_weight);
		directions.append(Vector4(direction.x, direction.y, direction.z, 0.0));
		colors.append(Vector4(radiance.r, radiance.g, radiance.b, 0.0));
	}

	if (!directions.is_empty()) {
		weather_parameters[StringName("planet_weather_light_count")] = directions.size();
		directions.resize(MAX_LIGHT_SOURCES);
		colors.resize(MAX_LIGHT_SOURCES);
		weather_parameters[StringName("planet_weather_light_directions")] = directions;
		weather_parameters[StringName("planet_weather_light_colors")] = colors;
	}
	return weather_parameters;
}

void SkyPlanetLightingNative::clear() {
	for (ObjectID id : lights) {
		retire_light(id);
	}
	lights.clear();
	weather_parameters.clear();
	dirty = true;
}

void SkyPlanetLightingNative::sync_lights(Node3D *p_rig) {
	const size_t count = std::min(int64_t(MAX_LIGHT_SOURCES), sources.size());
	while (lights.size() > count) {
		retire_light(lights.back());
		lights.pop_back();
	}
	lights.resize(count);
	for (size_t index = 0; index < count; ++index) {
		DirectionalLight3D *existing = find_light(lights[index]);
		if (existing != nullptr && !existing->is_queued_for_deletion() && existing->get_parent() == p_rig) {
			continue;
		}
		retire_light(lights[index]);
		DirectionalLight3D *light = memnew(DirectionalLight3D);
		light->set_name(String("PlanetLight%d") % Array::make(index + 1));
		light->set_sky_mode(DirectionalLight3D::SKY_MODE_LIGHT_ONLY);
		light->set_as_top_level(true);
		light->hide();
		p_rig->add_child(light, false, Node::INTERNAL_MODE_BACK);
		lights[index] = ObjectID(light->get_instance_id());
	}
}

void SkyCloudDaylightTransportNative::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("sample", "sun_height"), &SkyCloudDaylightTransportNative::sample);
}

Vector3 SkyCloudDaylightTransportNative::sample(double p_sun_height) {
	if (std::isnan(p_sun_height)) {
		return DISTANT_SKY.front();
	}
	const int last = DISTANT_SKY.size() - 1;
	const double position = std::clamp(p_sun_height, 0.0, 1.0) * last;
	const int lower = int(std::floor(position));
	const int upper = std::min(lower + 1, last);
	return DISTANT_SKY[lower].lerp(DISTANT_SKY[upper], position - lower);
}

} // namespace dynamic_sky
