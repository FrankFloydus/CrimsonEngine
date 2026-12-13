#include "spatial_weather.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {
namespace {
constexpr int VOLUMETRIC_CLOUD_MODE = 0;
constexpr double VISIBILITY_THRESHOLD = 0.0001;
const Vector3 ONE(1.0, 1.0, 1.0);

double fraction(double value) {
	return std::clamp(value, 0.0, 1.0);
}
}

DynamicSkyRadialStormRayVisual::DynamicSkyRadialStormRayVisual() {
	renderer.instantiate();
}

void DynamicSkyRadialStormRayVisual::_bind_methods() {
	ClassDB::bind_method(D_METHOD("flash_at", "world_position", "strength"), &DynamicSkyRadialStormRayVisual::flash_at);
}

void DynamicSkyRadialStormRayVisual::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY:
			if (!Engine::get_singleton()->is_editor_hint()) {
				renderer->initialize(this);
				set_process(true);
			}
			break;
		case NOTIFICATION_PROCESS:
			renderer->advance(this, get_process_delta_time());
			break;
	}
}

bool DynamicSkyRadialStormRayVisual::flash_at(const Vector3 &p_world_position, double p_strength) {
	return renderer->flash_at(this, p_world_position, p_strength);
}

void SkyRadialRayNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("initialize", "visual"), &SkyRadialRayNative::initialize);
	ClassDB::bind_method(D_METHOD("advance", "visual", "delta"), &SkyRadialRayNative::advance);
	ClassDB::bind_method(D_METHOD("flash_at", "visual", "world_position", "strength"), &SkyRadialRayNative::flash_at);
}

void SkyRadialRayNative::initialize(MeshInstance3D *visual) {
	if (!visual) {
		return;
	}
	random.instantiate();
	random->set_seed(UtilityFunctions::hash(visual->get_path()));
	next_flash = random->randf_range(0.65, 1.35);
	visual->set_visible(false);
}

Node3D *SkyRadialRayNative::resolve_sky(MeshInstance3D *visual) {
	const Ref<World3D> world = visual->get_world_3d();
	auto *cached = Object::cast_to<Node3D>(ObjectDB::get_instance(sky_id));
	if (cached && cached->is_inside_tree() && cached->get_world_3d() == world) {
		return cached;
	}
	sky_id = ObjectID();
	const TypedArray<Node> candidates = visual->get_tree()->get_nodes_in_group("dynamic_sky_worlds");
	for (int64_t index = 0; index < candidates.size(); ++index) {
		Object *node = candidates[index];
		auto *candidate = Object::cast_to<Node3D>(node);
		if (candidate && candidate->is_inside_tree() && candidate->get_world_3d() == world) {
			sky_id = ObjectID(candidate->get_instance_id());
			return candidate;
		}
	}
	return nullptr;
}

void SkyRadialRayNative::advance(MeshInstance3D *visual, double delta) {
	if (!visual || !visual->is_inside_tree() || random.is_null()) {
		return;
	}
	flash_age += delta;
	auto *storm = Object::cast_to<Node3D>(visual->get_parent());
	if (!storm || !storm->has_method("get_effective_alpha") || !bool(storm->get("distant_visuals_enabled")) ||
			double(storm->call("get_effective_alpha")) <= 0.5) {
		deactivate(visual);
		return;
	}
	const Camera3D *camera = visual->get_viewport()->get_camera_3d();
	Node3D *sky = resolve_sky(visual);
	if (!camera || !sky || int64_t(sky->call("get_cloud_mode")) != VOLUMETRIC_CLOUD_MODE ||
			bool(sky->call("is_space_mode")) || bool(sky->get("_observer_underwater"))) {
		deactivate(visual);
		return;
	}
	const Ref<Resource> profile = storm->get("weather");
	const Ref<ShaderMaterial> material = visual->get_material_override();
	if (profile.is_null() || material.is_null()) {
		deactivate(visual);
		return;
	}

	const double radius = storm->get("outer_radius");
	const double inner_fraction = storm->get("inner_radius_fraction");
	const Vector3 observer = camera->get_camera_transform().origin;
	const Vector3 storm_position = storm->get_global_position();
	double ground = sky->get_global_position().y;
	const double base = ground + 1000.0 * double(sky->call("_get_cloud_layer_value", StringName("cloud_base_km"), 0.60));
	if (base - ground < 10.0) {
		ground = base - 750.0;
	}
	center = Vector3(storm_position.x, base, storm_position.z);
	const Vector3 offset = observer - center;
	const double distance = Vector2(offset.x, offset.z).length();
	const double inner = radius * inner_fraction;
	const double influence = distance <= inner ? 1.0 : std::pow(fraction((radius - distance) / MAX(radius - inner, 0.001)), 2.0);
	const double far_range = MAX(double(storm->get("distant_fade_range")), 1.0);
	const double far_weight = 1.0 - fraction((offset.length() - radius) / far_range);
	const double thickness = 1000.0 * double(sky->call("_get_cloud_layer_value", StringName("cloud_thickness_km"), 0.70));
	const double below = 1.0 - fraction(offset.y / MAX(0.30 * thickness, 1.0));
	visibility = double(storm->call("get_visual_alpha")) * (1.0 - influence) * far_weight * below;
	if (visibility <= VISIBILITY_THRESHOLD) {
		deactivate(visual);
		return;
	}

	const double thunder = storm->call("get_thunder_strength");
	flash_budget += double(storm->get("obscured_lightning_rate")) * thunder * delta;
	if (flash_budget >= next_flash) {
		flash_budget -= next_flash;
		next_flash = random->randf_range(0.65, 1.35);
		const double angle = random->randf_range(0.0, Math::TAU);
		const double flash_distance = std::sqrt(random->randf()) * radius * Math::lerp(1.0, inner_fraction, 0.40);
		const Vector3 position = center + Vector3(std::cos(angle) * flash_distance, thickness * 0.08, std::sin(angle) * flash_distance);
		flash_at(visual, position, thunder * random->randf_range(0.60, 1.0));
	}

	const double precipitation = MAX(double(profile->get("rain")), double(profile->get("snow")));
	const double dense_fog = fraction(Math::inverse_lerp(0.70, 1.0, double(profile->get("fog_amount"))));
	const double dust = fraction(Math::inverse_lerp(0.30, 1.0, double(profile->get("dust"))));
	const double coverage = MAX(0.85 * precipitation, MAX(0.75 * dense_fog, 0.85 * dust));
	const double fog = coverage * MAX(double(storm->get("distant_fog_strength")), 0.0);
	const double flash = flash_envelope() * visibility * MAX(double(storm->get("obscured_lightning_intensity")), 0.0);
	const bool visible = fog > VISIBILITY_THRESHOLD || flash > VISIBILITY_THRESHOLD;
	visual->set_visible(visible);
	if (!visible) {
		return;
	}

	const double speed = MAX(double(storm->get("distant_fog_motion")), 0.0);
	const Vector3 wind = sky->call("get_wind_at", center);
	motion_seconds += delta * speed;
	wind_offset += Vector2(wind.x, wind.z) * (delta * speed);
	material->set_shader_parameter("storm_center", center);
	material->set_shader_parameter("outer_radius_m", radius);
	material->set_shader_parameter("ground_y", ground);
	material->set_shader_parameter("cloud_base_y", base);
	material->set_shader_parameter("fog_amount", fog);
	material->set_shader_parameter("fog_scale", MAX(double(storm->get("distant_fog_scale")), 0.1));
	material->set_shader_parameter("visual_opacity", visibility);
	material->set_shader_parameter("shaft_radiance", shaft_tint(sky, profile));
	material->set_shader_parameter("wind_offset_m", wind_offset);
	material->set_shader_parameter("motion_seconds", motion_seconds);
	material->set_shader_parameter("flash_position", center + flash_offset);
	material->set_shader_parameter("flash_strength", flash);
	material->set_shader_parameter("flash_radius_m", flash_radius);
}

bool SkyRadialRayNative::flash_at(MeshInstance3D *visual, const Vector3 &world_position, double strength) {
	if (!visual || visibility <= 0.0 || !world_position.is_finite() || !std::isfinite(strength) || strength <= 0.0 || random.is_null()) {
		return false;
	}
	const Node *storm = visual->get_parent();
	const Vector3 offset = world_position - center;
	if (!storm || Vector2(offset.x, offset.z).length() > double(storm->get("outer_radius"))) {
		return false;
	}
	flash_offset = offset;
	flash_age = 0.0;
	flash_duration = random->randf_range(0.75, 2.0);
	flash_radius = random->randf_range(2550.0, 3150.0) * 0.36;
	flash_strength = MIN(strength, 1.0);
	return true;
}

double SkyRadialRayNative::flash_envelope() const {
	if (flash_age >= flash_duration) {
		return 0.0;
	}
	const double attack = Math::smoothstep(0.0, 0.026, flash_age);
	const double tail = 1.0 - Math::smoothstep(0.35, 1.0, flash_age / flash_duration);
	const double pulses = std::exp(-5.8 * flash_age) + 0.41 * std::exp(-std::pow((flash_age - 0.18) * 15.0, 2.0));
	return attack * tail * pulses * flash_strength;
}

Vector3 SkyRadialRayNative::shaft_tint(Node3D *sky, const Ref<Resource> &profile) {
	const Vector3 sun_direction = sky->call("get_sun_direction");
	const Vector3 moon_direction = sky->call("get_moon_direction");
	const double daylight = Math::smoothstep(-0.10, 0.25, double(sun_direction.y));
	const double moonlight = Math::smoothstep(0.0, 0.62, double(moon_direction.y));
	const double coverage = profile->get("cloud_coverage");
	const double overcast = Math::smoothstep(0.55, 1.0, coverage);
	const Color day_fog = sky->get("day_fog_color");
	const Color overcast_fog = sky->get("overcast_fog_color");
	const Color sky_day = day_fog.lerp(overcast_fog, overcast).srgb_to_linear();
	const double deck_shade = Math::smoothstep(0.50, 0.75, coverage);
	const double snow = fraction(double(profile->get("snow")) - double(profile->get("rain")));
	const Vector3 shade_tint = Vector3(0.27, 0.42, 0.68).lerp(Vector3(0.51, 0.60, 0.73), snow);
	const Vector3 shadowed_day = Vector3(sky_day.r, sky_day.g, sky_day.b) * ONE.lerp(shade_tint, deck_shade);
	const Color night_fog = sky->get("night_fog_color");
	const Color sky_night = night_fog.srgb_to_linear();
	const Vector3 night = Vector3(sky_night.r, sky_night.g, sky_night.b) * (1.0 + 0.55 * moonlight);
	Vector3 tint = night.lerp(shadowed_day, daylight);
	const double luma = tint.dot(Vector3(0.2126, 0.7152, 0.0722));
	tint = Vector3(luma, luma, luma).lerp(tint, 0.8);
	tint *= ONE.lerp(Vector3(1.3, 0.699, 0.351), double(profile->get("dust")));
	return tint * Math::lerp(1.0, 0.5, fraction(Math::inverse_lerp(0.50, 0.75, coverage)));
}

void SkyRadialRayNative::deactivate(MeshInstance3D *visual) {
	visual->set_visible(false);
	visibility = 0.0;
	flash_budget = 0.0;
}

} // namespace dynamic_sky
