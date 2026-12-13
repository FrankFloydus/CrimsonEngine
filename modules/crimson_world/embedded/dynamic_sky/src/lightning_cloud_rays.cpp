#include "lightning.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/plane_mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

#include <algorithm>

namespace dynamic_sky {

namespace {

constexpr double CARD_DROP_M = 80.0;
constexpr double LIFETIME_SCALE = 0.75;
constexpr double RADIANCE_SCALE = 0.035;
constexpr double NOISE_AMOUNT = 0.15;
constexpr double NOISE_SPEED = 5.0;

} // namespace

void SkyCloudRaysNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("ready", "owner"), &SkyCloudRaysNative::ready);
	ClassDB::bind_method(D_METHOD("begin", "owner", "cloud_position", "strike_duration", "noise_phase"), &SkyCloudRaysNative::begin);
	ClassDB::bind_method(D_METHOD("set_environment", "owner", "cloud_top_m", "wind"), &SkyCloudRaysNative::set_environment);
	ClassDB::bind_method(D_METHOD("set_effect_tint", "tint"), &SkyCloudRaysNative::set_effect_tint);
	ClassDB::bind_method(D_METHOD("clear", "owner"), &SkyCloudRaysNative::clear);
	ClassDB::bind_method(D_METHOD("advance", "owner", "delta", "default_envelope"), &SkyCloudRaysNative::advance);
}

void SkyCloudRaysNative::ready(MeshInstance3D *p_owner) {
	material = p_owner->get_material_override();
	if (Engine::get_singleton()->is_editor_hint() && !bool(p_owner->get("editor_preview"))) {
		p_owner->set_process(false);
		return;
	}
	clear(p_owner);
	supported = material.is_valid() && RenderingServer::get_singleton()->get_current_rendering_method() == StringName("forward_plus");
	if (!supported) {
		return;
	}
	noise.instantiate();
	noise->set_seed(128021);
	noise->set_noise_type(FastNoiseLite::TYPE_SIMPLEX_SMOOTH);
	noise->set_frequency(1.0);
	noise->set_fractal_type(FastNoiseLite::FRACTAL_NONE);
	const Ref<PlaneMesh> plane = p_owner->get_mesh();
	if (plane.is_valid()) {
		material->set_shader_parameter("card_half_extent_m", plane->get_size() * 0.5);
	}
}

void SkyCloudRaysNative::begin(MeshInstance3D *p_owner, const Vector3 &p_cloud_position, double p_strike_duration, double p_noise_phase) {
	clear(p_owner);
	if (!supported || double(p_owner->get("intensity")) <= 0.0 || p_strike_duration <= 0.0) {
		return;
	}
	age = 0.0;
	lifetime = p_strike_duration * LIFETIME_SCALE;
	phase = p_noise_phase;
	const Vector3 center = p_cloud_position - Vector3(0, CARD_DROP_M, 0);
	p_owner->set_global_position(center);
	material->set_shader_parameter("card_center", center);
	material->set_shader_parameter("cloud_top_m", cloud_top_m);
	material->set_shader_parameter("wind_mps", wind);
	p_owner->set_process(true);
}

void SkyCloudRaysNative::set_environment(MeshInstance3D *p_owner, double p_cloud_top_m, const Vector2 &p_wind) {
	if (!Math::is_equal_approx(cloud_top_m, p_cloud_top_m)) {
		cloud_top_m = p_cloud_top_m;
		if (material.is_valid() && p_owner->is_processing()) {
			material->set_shader_parameter("cloud_top_m", cloud_top_m);
		}
	}
	if (!wind.is_equal_approx(p_wind)) {
		wind = p_wind;
		if (material.is_valid() && p_owner->is_processing()) {
			material->set_shader_parameter("wind_mps", wind);
		}
	}
}

void SkyCloudRaysNative::set_effect_tint(const Vector3 &p_tint) {
	if (material.is_valid()) {
		material->set_shader_parameter("effect_tint_multiplier", p_tint);
	}
}

void SkyCloudRaysNative::clear(MeshInstance3D *p_owner) {
	p_owner->hide();
	p_owner->set_process(false);
}

void SkyCloudRaysNative::advance(MeshInstance3D *p_owner, double p_delta, const Ref<Curve> &p_default_envelope) {
	age += p_delta;
	if (age >= lifetime || !supported) {
		clear(p_owner);
		return;
	}
	const double relative_age = age / lifetime;
	const double modulation = noise->get_noise_3d(age * NOISE_SPEED + phase, 0.17, 0.53);
	const double flicker = 1.0 + std::clamp(modulation * NOISE_AMOUNT, 0.0, 2.0);
	Ref<Curve> pulse = p_owner->get("envelope");
	if (pulse.is_null()) {
		pulse = p_default_envelope;
	}
	const double radiance = pulse.is_valid() ? pulse->sample(relative_age) * flicker * double(p_owner->get("intensity")) * RADIANCE_SCALE : 0.0;
	p_owner->set_visible(radiance > 0.00001);
	if (p_owner->is_visible()) {
		material->set_shader_parameter("particle_rgb", radiance);
		material->set_shader_parameter("relative_age", relative_age);
	}
}

} // namespace dynamic_sky
