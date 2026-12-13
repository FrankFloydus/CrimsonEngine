#include "crimson_waterfall_rebound.h"

#include "core/object/object.h"
#include "scene/3d/gpu_particles_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

namespace {

const char *const REBOUND_PROCESS = R"SHADER(
shader_type particles;
render_mode disable_force;

uniform float strike_width;
uniform float drop_energy;
uniform float pool_grade;
uniform bool authored = false;

float random01(inout uint state) {
	state = state * 747796405u + 2891336453u;
	uint bits = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return float((bits >> 22u) ^ bits) * (1.0 / 4294967295.0);
}

void start() {
	uint state = RANDOM_SEED ^ (NUMBER * 1597334677u);
	float side = random01(state) < 0.5 ? -1.0 : 1.0;
	float shoulder = step(0.39, random01(state));
	float across_seed = random01(state);
	float across = side * strike_width * mix(0.46 * across_seed, mix(0.34, 0.48, across_seed), shoulder);
	float from_strike = mix(-0.14, 0.90, random01(state)) + shoulder * 0.43;
	float vertical = mix(2.0, 5.28, pow(random01(state), 0.91)) * mix(0.77, 1.0, drop_energy);
	float outflow = mix(1.2, 4.4, random01(state)) * mix(0.8, 1.0, drop_energy) + shoulder * 2.20;
	float crossflow = mix(-0.90, 0.90, random01(state)) + side * mix(0.35, 2.11, shoulder);
	float diameter = mix(0.006, 0.025, pow(random01(state), 1.34));

	TRANSFORM = mat4(1.0);
	TRANSFORM[3].xyz = vec3(across, pool_grade * from_strike + mix(0.038, 0.16, random01(state)), from_strike);
	VELOCITY = vec3(crossflow, vertical, outflow);
	COLOR = vec4(1.0);
	// The draw shader consumes diameter, elapsed seconds and per-drop
	// brightness. Retire each bead when it reaches the graded pool.
	float light_seed = random01(state);
	CUSTOM = vec4(diameter, 0.0, light_seed, mix(0.52, 1.10, random01(state)));
	if (authored) {
		float x = (random01(state) * 2.0 - 1.0) * min(strike_width * 0.30, 3.25);
		float z = (random01(state) * 2.0 - 1.0) * 1.76;
		float azimuth = random01(state) * TAU;
		float declination = random01(state);
		float speed = mix(0.62, 10.67, random01(state)) * drop_energy;
		TRANSFORM[3].xyz = vec3(x, pool_grade * z + 0.125, z);
		VELOCITY = speed * vec3(cos(azimuth) * sin(declination), cos(declination), sin(azimuth) * sin(declination));
		VELOCITY.xz += vec2(x, z) * (0.44 * exp(-0.13 * dot(vec2(x, z), vec2(x, z))));
		CUSTOM = vec4(mix(0.006, 0.018, random01(state)), 0.0, light_seed, mix(1.10, 1.23, random01(state)));
	}
}

void process() {
	CUSTOM.y += DELTA;
	VELOCITY.y -= 9.81 * DELTA;
	VELOCITY.xz *= exp(-0.49 * DELTA);
	if (authored) {
		// Store the direction and speed for the velocity-aligned draw.
		TRANSFORM[2].xyz = length(VELOCITY) > 0.01 ? VELOCITY : vec3(0.0, 0.01, 0.0);
	}
	float waterline = pool_grade * TRANSFORM[3].z;
	if (CUSTOM.y >= CUSTOM.w || (TRANSFORM[3].y < waterline + 0.014 && VELOCITY.y < 0.0)) {
		ACTIVE = false;
	}
}
)SHADER";

const char *const REBOUND_DRAW = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, shadows_disabled, ambient_light_disabled;

instance uniform vec3 crimson_water_effect_light : instance_index(4) = vec3(1.0);
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform bool authored = false;

varying flat float lifetime;
varying flat float brightness;
varying flat float pixel_coverage;

void vertex() {
	lifetime = clamp(INSTANCE_CUSTOM.y / max(INSTANCE_CUSTOM.w, 0.001), 0.0, 1.0);
	brightness = INSTANCE_CUSTOM.z;
	mat4 particle = MODELVIEW_MATRIX;
	float diameter = INSTANCE_CUSTOM.x;

	// Preserve energy when a distant droplet is smaller than a pixel.
	// A tiny round footprint survives filtering without a velocity streak.
	float projective = abs(PROJECTION_MATRIX[3][3]) < 0.5 ? max(0.14, -particle[3].z) : 1.0;
	float pixel_size = 2.0 * projective / max(abs(PROJECTION_MATRIX[1][1]) * VIEWPORT_SIZE.y, 1.0);
	float visible_size = max(diameter, pixel_size * 2.70);
	pixel_coverage = min(1.0, 0.25 + 1.04 * sqrt(diameter / max(visible_size, 0.001)));
	MODELVIEW_MATRIX = mat4(vec4(visible_size, 0.0, 0.0, 0.0), vec4(0.0, visible_size, 0.0, 0.0),
			vec4(0.0, 0.0, 1.0, 0.0), particle[3]);
	MODELVIEW_NORMAL_MATRIX = mat3(1.0);
	if (authored) {
		vec2 projected = particle[2].xy;
		float speed = length(projected);
		vec2 direction = speed > 0.01 ? projected / speed : vec2(0.0, 1.0);
		float stretch = mix(1.0, 2.9, smoothstep(0.05, 1.78, speed));
		MODELVIEW_MATRIX[0].xy = vec2(direction.y, -direction.x) * visible_size;
		MODELVIEW_MATRIX[1].xy = direction * (visible_size * stretch);
		pixel_coverage /= sqrt(stretch);
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	float round_mask = 1.0 - smoothstep(0.06, 0.96, dot(point, point));
	if (round_mask < 0.006 || pixel_coverage < 0.014) {
		discard;
	}
	float contact = 1.0;
	float depth = texture(scene_depth, SCREEN_UV).r;
	if (depth > 0.000001) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
		vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
		vec4 opaque = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
		float gap = VERTEX.z - opaque.z / max(opaque.w, 0.00001);
		contact = smoothstep(0.0, authored ? 0.42 : 0.095, gap);
	}
	float entry = smoothstep(0.0, 0.075, lifetime);
	float exit = 1.0 - smoothstep(0.78, 1.0, lifetime);
	float near_fade = smoothstep(0.38, 1.1, -VERTEX.z);
	float far_fade = 1.0 - smoothstep(24.0, 48.0, -VERTEX.z);
	vec3 body_color = vec3(0.61, 0.68, 0.665);
	ALBEDO = body_color;
	float glint = smoothstep(0.31, 0.93, brightness);
	EMISSION = body_color * mix(0.43, authored ? 1.30 : 1.86, glint) * crimson_water_effect_light * EXPOSURE;
	ROUGHNESS = 0.87;
	SPECULAR = 0.0;
	ALPHA = round_mask * pixel_coverage * contact * entry * exit * near_fade * far_fade * mix(0.52, 0.98, glint);
}

void light() {
	vec3 light_color = LIGHT_COLOR / 3.14159265;
	DIFFUSE_LIGHT += min(light_color * 0.20, vec3(0.20)) * ATTENUATION;
}
)SHADER";

Ref<Shader> get_rebound_shader(ObjectID &r_id, const char *p_code, bool p_weather_effect = false) {
	Ref<Shader> shader = ObjectDB::get_instance<Shader>(r_id);
	if (shader.is_null()) {
		shader.instantiate();
		if (p_weather_effect) {
			shader->set_name("Crimson Water Weather Effect");
		}
		shader->set_code(p_code);
		r_id = shader->get_instance_id();
	}
	return shader;
}

} // namespace

void add_crimson_waterfall_rebound(Node3D *p_parent, const Vector3 &p_landing, const Vector3 &p_downstream,
		real_t p_width, real_t p_drop, real_t p_receiving_grade, uint32_t p_seed, bool p_authored) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(!p_landing.is_finite() || !p_downstream.is_finite() || !Math::is_finite(p_width) ||
			!Math::is_finite(p_drop) || !Math::is_finite(p_receiving_grade));
	const Vector3 downstream = Vector3(p_downstream.x, 0.0, p_downstream.z).normalized();
	if (downstream.is_zero_approx() || p_width < 0.5 || p_drop < 2.4) {
		return;
	}

	const real_t energy = Math::smoothstep(real_t(2.40), real_t(10.20), p_drop);
	static ObjectID process_shader_id;
	static ObjectID draw_shader_id;
	Ref<ShaderMaterial> process_material;
	process_material.instantiate();
	process_material->set_shader(get_rebound_shader(process_shader_id, REBOUND_PROCESS));
	process_material->set_shader_parameter(SNAME("strike_width"), p_width);
	process_material->set_shader_parameter(SNAME("drop_energy"), energy);
	process_material->set_shader_parameter(SNAME("pool_grade"), p_receiving_grade);
	process_material->set_shader_parameter(SNAME("authored"), p_authored);

	Ref<ShaderMaterial> draw_material;
	draw_material.instantiate();
	draw_material->set_shader(get_rebound_shader(draw_shader_id, REBOUND_DRAW, true));
	draw_material->set_render_priority(12);
	draw_material->set_shader_parameter(SNAME("authored"), p_authored);
	Ref<QuadMesh> bead;
	bead.instantiate();
	bead->set_size(Vector2(1.0, 1.0));
	bead->set_material(draw_material);

	const Vector3 up(0.0, 1.0, 0.0);
	const real_t radius = p_width * real_t(0.5) + real_t(3.45);
	const real_t grade_reach = p_receiving_grade * real_t(8.5);
	GPUParticles3D *spray = memnew(GPUParticles3D);
	spray->set_name(SNAME("ImpactReboundDroplets"));
	spray->set_transform(Transform3D(Basis(up.cross(downstream), up, downstream), p_landing));
	spray->set_use_local_coordinates(true);
	spray->set_use_fixed_seed(true);
	spray->set_seed(p_seed ^ 0xc16e9417u);
	spray->set_amount(p_authored ? 74 : CLAMP(int(Math::ceil(p_width * Math::lerp(real_t(7.1), real_t(22.0), energy))), 48, 380));
	spray->set_lifetime(p_authored ? 1.23 : 1.14);
	spray->set_pre_process_time(spray->get_lifetime());
	spray->set_fixed_fps(60);
	spray->set_interpolate(true);
	spray->set_visibility_aabb(AABB(Vector3(-radius, MIN(real_t(0.0), grade_reach) - 0.20, -0.55),
			Vector3(radius * 2.0, Math::abs(grade_reach) + 2.20, 9.05)));
	spray->set_visibility_range_end(56.0);
	spray->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	spray->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	spray->set_process_material(process_material);
	spray->set_draw_pass_mesh(0, bead);
	p_parent->add_child(spray, false, Node::INTERNAL_MODE_BACK);
}
