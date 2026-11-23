/**************************************************************************/
/*  crimson_sky.cpp                                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "crimson_sky.h"

#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/math/vector4.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/shader.h"

namespace {

const char *const SKY_SHADER = R"SKY(
shader_type sky;
render_mode use_half_res_pass, disable_fog;

uniform vec4 sky_top : source_color = vec4(0.26, 0.52, 0.85, 1.0);
uniform vec4 sky_horizon : source_color = vec4(0.60, 0.74, 0.87, 1.0);
uniform vec4 sun_color : source_color = vec4(1.0, 0.95, 0.86, 1.0);
uniform vec3 sun_direction = vec3(0.0, 1.0, 0.0);
uniform vec3 sun_disc_direction = vec3(0.0, 1.0, 0.0);
uniform float sun_energy = 1.0;
uniform vec4 sun_disc_color : source_color = vec4(1.0, 0.95, 0.86, 1.0);
uniform vec4 sun_glare_color : source_color = vec4(0.0, 0.0, 0.0, 1.0);
uniform float sun_disc_visibility = 1.0;
uniform float sun_glare_strength = 0.0;
uniform bool use_celestial_timing = false;
uniform vec4 moon_color : source_color = vec4(0.87, 0.90, 1.0, 1.0);
uniform vec4 second_moon_color : source_color = vec4(0.96, 0.84, 0.75, 1.0);
uniform vec3 moon_direction = vec3(0.0, -1.0, 0.0);
uniform vec3 second_moon_direction = vec3(0.0, -1.0, 0.0);
// Phase (zero is new), visibility and angular radius in radians.
uniform vec3 moon_parameters = vec3(0.5, 0.0, 0.012);
uniform vec3 second_moon_parameters = vec3(0.5, 0.0, 0.008);
uniform float stars_visibility = 0.0;
uniform vec4 stars_color : source_color = vec4(1.0);
uniform float star_rotation = 0.0;
uniform samplerCube star_map : filter_linear_mipmap, repeat_disable;
uniform sampler2D lunar_surface : filter_linear_mipmap, repeat_disable;
uniform sampler2D second_lunar_surface : filter_linear_mipmap, repeat_disable;

uniform float cloud_transition = 0.0;
uniform sampler2D default_cloud_density : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D low_cloud_from_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D low_cloud_to_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D high_cloud_from_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D high_cloud_to_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform bvec2 low_cloud_textures = bvec2(false);
uniform bvec2 high_cloud_textures = bvec2(false);
// Current and next coverage, opacity and projection scale.
uniform vec4 low_cloud_parameters = vec4(0.0, 0.0, 1.0, 1.0);
uniform vec4 high_cloud_parameters = vec4(0.0, 0.0, 1.0, 1.0);
uniform vec4 low_cloud_offsets = vec4(0.0);
uniform vec4 high_cloud_offsets = vec4(0.0);
uniform vec4 low_cloud_tint : source_color = vec4(1.0);
uniform vec4 high_cloud_tint : source_color = vec4(1.0);

float cloud_alpha(float density, float coverage) {
	float edge = mix(0.90, 0.22, coverage);
	return smoothstep(edge - 0.07, edge + 0.10, density) * smoothstep(0.0, 0.10, coverage);
}

float cloud_density(sampler2D cloud_texture, bool custom_texture, vec2 position) {
	if (custom_texture) {
		vec4 sample_color = texture(cloud_texture, position);
		return sample_color.r * sample_color.a;
	}
	return texture(default_cloud_density, position).r;
}

vec4 draw_cloud_layer(vec3 ray, vec2 chart, sampler2D from_texture, sampler2D to_texture, bvec2 custom_textures, vec4 parameters, vec4 offsets, vec3 tint) {
	if (max(parameters.x, parameters.y) < 0.0001 || parameters.z <= 0.0 || ray.y <= 0.0) {
		return vec4(0.0);
	}
	vec2 scaled_chart = chart * parameters.w;
	float density;
	float alpha;
	if (cloud_transition <= 0.0) {
		density = cloud_density(from_texture, custom_textures.x, scaled_chart + offsets.xy);
		alpha = cloud_alpha(density, parameters.x);
	} else if (cloud_transition >= 1.0) {
		density = cloud_density(to_texture, custom_textures.y, scaled_chart + offsets.zw);
		alpha = cloud_alpha(density, parameters.y);
	} else {
		float from_density = cloud_density(from_texture, custom_textures.x, scaled_chart + offsets.xy);
		float to_density = cloud_density(to_texture, custom_textures.y, scaled_chart + offsets.zw);
		density = mix(from_density, to_density, cloud_transition);
		alpha = mix(cloud_alpha(from_density, parameters.x), cloud_alpha(to_density, parameters.y), cloud_transition);
	}
	float daylight = smoothstep(-0.16, 0.26, sun_direction.y);
	float twilight = 1.0 - smoothstep(0.05, 0.35, abs(sun_direction.y + 0.04));
	float forward_scatter = pow(max(dot(ray, sun_direction), 0.0), 11.0);
	vec3 night_light = sky_top.rgb * 1.16 + sky_horizon.rgb * 0.33;
	vec3 diffuse_light = mix(night_light, mix(sky_horizon.rgb, vec3(0.84, 0.86, 0.89), 0.62), daylight);
	vec3 scattered_light = sun_color.rgb * forward_scatter * (daylight * 0.16 + twilight * 0.38);
	// Dense centers stay shaded while thinner wisps catch forward scattering.
	vec3 cloud_light = tint * (diffuse_light * (1.08 - 0.56 * density) + scattered_light * (1.3 - density));
	alpha *= smoothstep(0.0, 0.11, ray.y) * parameters.z;
	return vec4(cloud_light * alpha, alpha);
}

vec4 render_clouds(vec3 ray) {
	vec2 common_chart = ray.xz / (max(ray.y, 0.0) + 0.22);
	vec2 low_chart = common_chart * 0.34;
	vec2 high_chart = mat2(vec2(0.83, 0.56), vec2(-0.56, 0.83)) * common_chart * vec2(0.19, 0.29);
	vec4 lower = draw_cloud_layer(ray, low_chart, low_cloud_from_texture, low_cloud_to_texture, low_cloud_textures, low_cloud_parameters, low_cloud_offsets, low_cloud_tint.rgb);
	vec4 upper = draw_cloud_layer(ray, high_chart, high_cloud_from_texture, high_cloud_to_texture, high_cloud_textures, high_cloud_parameters, high_cloud_offsets, high_cloud_tint.rgb);
	return lower + upper * (1.0 - lower.a);
}

vec3 render_atmosphere(vec3 ray) {
	float elevation = max(ray.y, 0.0);
	float horizon_haze = exp(-elevation * 3.7);
	vec3 atmosphere = mix(sky_top.rgb, sky_horizon.rgb, horizon_haze);
	float mu = max(dot(ray, sun_direction), 0.0);
	float daylight = smoothstep(-0.13, 0.16, sun_direction.y);
	float twilight = 1.0 - smoothstep(0.03, 0.42, abs(sun_direction.y + 0.035));
	float low_haze = exp(-abs(ray.y - sun_direction.y) * 5.8);
	atmosphere += sun_color.rgb * (pow(mu, 7.0) * low_haze * twilight * 0.29 +
		pow(mu, 48.0) * daylight * 0.12);
	if (ray.y < 0.0) {
		atmosphere *= mix(1.0, 0.39, smoothstep(0.0, 0.88, -ray.y));
	}
	return atmosphere;
}

vec3 render_stars(vec3 ray) {
	if (stars_visibility <= 0.0 || ray.y <= 0.0 || !any(greaterThan(stars_color.rgb, vec3(0.0)))) {
		return vec3(0.0);
	}
	vec3 pole = normalize(vec3(0.0, 0.83, 0.56));
	float angle_sine = sin(star_rotation);
	float angle_cosine = cos(star_rotation);
	vec3 celestial_ray = ray * angle_cosine + cross(pole, ray) * angle_sine +
		pole * dot(pole, ray) * (1.0 - angle_cosine);
	vec3 stars = texture(star_map, celestial_ray).rgb * 1.4;
	float galaxy = exp(-abs(dot(celestial_ray, normalize(vec3(0.61, 0.25, 0.75)))) * 17.0);
	stars += vec3(0.006, 0.008, 0.014) * galaxy;
	return stars * stars_color.rgb * stars_visibility * smoothstep(0.0, 0.24, ray.y);
}

vec3 draw_sun(vec3 atmosphere, vec3 ray) {
	float angle_cosine = dot(ray, sun_disc_direction);
	float edge = max(fwidth(angle_cosine) * 0.50, 0.0000010);
	float disk = smoothstep(0.999989 - edge, 0.999989 + edge, angle_cosine);
	float strength = use_celestial_timing ? 5.8 : 2.1 + min(sun_energy, 4.0) * 3.5;
	float halo = pow(max(angle_cosine, 0.0), 128.0);
	return atmosphere + sun_disc_color.rgb * (disk * strength * sun_disc_visibility) +
			sun_glare_color.rgb * (halo * sun_glare_strength);
}

vec3 draw_moon(vec3 atmosphere, vec3 ray, vec3 direction, vec3 tint, vec3 parameters, sampler2D surface_map) {
	if (parameters.y <= 0.0 || direction.y <= -parameters.z || !any(greaterThan(tint, vec3(0.0)))) {
		return atmosphere;
	}
	float angle_cosine = dot(ray, direction);
	float radius_cosine = cos(parameters.z);
	float halo_edge = radius_cosine - 0.002;
	if (angle_cosine < halo_edge) {
		return atmosphere;
	}
	vec3 reference_axis = abs(direction.y) > 0.94 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
	vec3 side = normalize(cross(reference_axis, direction));
	vec3 up = cross(direction, side);
	vec2 moon_xy = vec2(dot(ray, side), dot(ray, up)) / sin(parameters.z);
	float radius_squared = dot(moon_xy, moon_xy);
	float edge = max(fwidth(angle_cosine) * 0.48, 0.0000015);
	float disk = smoothstep(radius_cosine - edge, radius_cosine + edge, angle_cosine);
	vec3 surface = vec3(moon_xy, sqrt(max(1.0 - radius_squared, 0.0)));
	float phase_angle = parameters.x * TAU;
	vec3 light_direction = vec3(sin(phase_angle), 0.0, -cos(phase_angle));
	float illuminated = max(dot(surface, light_direction), 0.0);
	float grain = texture(surface_map, moon_xy * 0.5 + 0.5).r;
	float visible = parameters.y * smoothstep(-parameters.z, parameters.z, ray.y);
	vec3 lunar_glow = tint * (0.035 + illuminated * 2.10) * grain;
	float halo = exp(-(1.0 - angle_cosine) * 1300.0) * (0.5 - 0.5 * cos(phase_angle));
	halo *= smoothstep(halo_edge, halo_edge + 0.0008, angle_cosine);
	if (use_celestial_timing) {
		return atmosphere + tint * (illuminated * 2.10 * grain * disk + halo * 0.035) * visible;
	}
	return mix(atmosphere + tint * halo * visible * 0.035, lunar_glow, disk * visible);
}

void sky() {
	vec3 ray = normalize(EYEDIR);
	if (AT_HALF_RES_PASS) {
		vec4 clouds = render_clouds(ray);
		COLOR = clouds.rgb;
		ALPHA = clouds.a;
	} else {
		vec3 atmosphere = render_atmosphere(ray) + render_stars(ray);
		atmosphere = draw_sun(atmosphere, ray);
		atmosphere = draw_moon(atmosphere, ray, moon_direction, moon_color.rgb, moon_parameters, lunar_surface);
		atmosphere = draw_moon(atmosphere, ray, second_moon_direction, second_moon_color.rgb, second_moon_parameters, second_lunar_surface);
		// Use the same atmospheric and cloud composition in the radiance map.
		COLOR = atmosphere * (1.0 - HALF_RES_COLOR.a) + HALF_RES_COLOR.rgb;
	}
}
)SKY";

uint32_t noise_hash(uint32_t p_x, uint32_t p_y, uint32_t p_seed) {
	uint32_t value = p_x * 0x8da6b343u ^ p_y * 0xd8163841u ^ p_seed * 0xcb1ab31fu;
	value ^= value >> 16;
	value *= 0x7feb352du;
	value ^= value >> 15;
	value *= 0x846ca68bu;
	return value ^ (value >> 16);
}

float noise_value(uint32_t p_x, uint32_t p_y, uint32_t p_seed) {
	return float(noise_hash(p_x, p_y, p_seed) >> 8) / 16777215.0f;
}

float periodic_noise(float p_u, float p_v, int p_period, uint32_t p_seed) {
	float x = p_u * p_period;
	float y = p_v * p_period;
	int ix = int(x);
	int iy = int(y);
	float dx = x - ix;
	float dy = y - iy;
	float x_blend = dx * dx * (3.0f - 2.0f * dx);
	float y_blend = dy * dy * (3.0f - 2.0f * dy);
	int x0 = ix % p_period;
	int y0 = iy % p_period;
	int x1 = (ix + 1) % p_period;
	int y1 = (iy + 1) % p_period;
	return Math::lerp(
			Math::lerp(noise_value(x0, y0, p_seed), noise_value(x1, y0, p_seed), x_blend),
			Math::lerp(noise_value(x0, y1, p_seed), noise_value(x1, y1, p_seed), x_blend), y_blend);
}

Ref<ImageTexture> texture_from_pixels(int p_width, int p_height, Image::Format p_format, const PackedByteArray &p_pixels) {
	Ref<Image> image = Image::create_from_data(p_width, p_height, false, p_format, p_pixels);
	image->generate_mipmaps();
	return ImageTexture::create_from_image(image);
}

uint8_t byte_channel(float p_value) {
	return uint8_t(CLAMP(p_value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

Ref<ImageTexture> make_cloud_density() {
	constexpr int size = 256;
	PackedByteArray pixels;
	pixels.resize(size * size);
	uint8_t *data = pixels.ptrw();
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			float u = float(x) / size;
			float v = float(y) / size;
			float density = periodic_noise(u, v, 3, 41) * 0.36f +
					periodic_noise(u, v, 7, 52) * 0.31f +
					periodic_noise(u, v, 15, 63) * 0.18f +
					periodic_noise(u, v, 31, 74) * 0.10f +
					periodic_noise(u, v, 63, 85) * 0.05f;
			data[y * size + x] = byte_channel((density - 0.15f) * 1.43f);
		}
	}
	return texture_from_pixels(size, size, Image::FORMAT_R8, pixels);
}

Ref<Cubemap> make_star_map() {
	constexpr int size = 512;
	constexpr int candidates_per_face = 660;
	Vector<Ref<Image>> faces;
	for (int face = 0; face < 6; ++face) {
		PackedByteArray pixels;
		pixels.resize(size * size * 3);
		pixels.fill(0);
		uint8_t *data = pixels.ptrw();
		const uint32_t seed = 409 + 79 * face;
		for (int star = 0; star < candidates_per_face; ++star) {
			float u = noise_value(star, 0, seed);
			float v = noise_value(star, 1, seed);
			float s = 2.0f * u - 1.0f;
			float t = 2.0f * v - 1.0f;
			// Each cubemap texel covers less solid angle near the corners.
			if (noise_value(star, 2, seed) > Math::pow(1.0f + s * s + t * t, -1.5f)) {
				continue;
			}
			float strength = 0.03f + 0.97f * Math::pow(noise_value(star, 3, seed), 7.0f);
			float spectral_color = noise_value(star, 4, seed);
			int x = CLAMP(int(u * size), 1, size - 2);
			int y = CLAMP(int(v * size), 1, size - 2);
			int offset = (y * size + x) * 3;
			data[offset] = MAX(data[offset], byte_channel(strength * (1.0f - spectral_color * 0.24f)));
			data[offset + 1] = MAX(data[offset + 1], byte_channel(strength * 0.88f));
			data[offset + 2] = MAX(data[offset + 2], byte_channel(strength * (0.76f + spectral_color * 0.24f)));
		}
		Ref<Image> image = Image::create_from_data(size, size, false, Image::FORMAT_RGB8, pixels);
		image->generate_mipmaps();
		faces.push_back(image);
	}
	Ref<Cubemap> stars;
	stars.instantiate();
	ERR_FAIL_COND_V(stars->create_from_images(faces) != OK, Ref<Cubemap>());
	return stars;
}

Ref<ImageTexture> make_lunar_surface(bool p_secondary) {
	constexpr int size = 192;
	// Original impact pattern with irregularly distributed basins and lighter rings.
	constexpr float primary_craters[][3] = {
		{ 0.33f, 0.42f, 0.118f }, { 0.59f, 0.32f, 0.093f }, { 0.53f, 0.66f, 0.072f },
		{ 0.70f, 0.53f, 0.104f }, { 0.43f, 0.24f, 0.048f }, { 0.27f, 0.59f, 0.049f },
		{ 0.43f, 0.49f, 0.034f }, { 0.62f, 0.74f, 0.041f }, { 0.72f, 0.34f, 0.028f },
		{ 0.39f, 0.74f, 0.032f }, { 0.57f, 0.55f, 0.026f }, { 0.78f, 0.56f, 0.035f },
	};
	constexpr float secondary_craters[][3] = {
		{ 0.42f, 0.31f, 0.068f }, { 0.59f, 0.64f, 0.146f }, { 0.65f, 0.28f, 0.053f },
		{ 0.27f, 0.48f, 0.035f }, { 0.35f, 0.65f, 0.074f }, { 0.63f, 0.49f, 0.034f },
		{ 0.51f, 0.32f, 0.036f }, { 0.67f, 0.72f, 0.048f }, { 0.73f, 0.35f, 0.032f },
		{ 0.31f, 0.56f, 0.045f }, { 0.45f, 0.55f, 0.056f }, { 0.70f, 0.49f, 0.044f },
	};
	const auto &craters = p_secondary ? secondary_craters : primary_craters;
	const uint32_t noise_seed = p_secondary ? 1181 : 720;
	PackedByteArray pixels;
	pixels.resize(size * size);
	uint8_t *data = pixels.ptrw();
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			float u = (float(x) + 0.5f) / size;
			float v = (float(y) + 0.5f) / size;
			float albedo = 0.36f + 0.23f * periodic_noise(u, v, 5, noise_seed) +
					0.12f * periodic_noise(u, v, 17, noise_seed + 1) + 0.10f * periodic_noise(u, v, 57, noise_seed + 2);
			for (const auto &crater : craters) {
				float du = (u - crater[0]) / crater[2];
				float dv = (v - crater[1]) / crater[2];
				float distance_squared = du * du + dv * dv;
				if (distance_squared < 1.44f) {
					float distance = Math::sqrt(distance_squared);
					albedo -= 0.23f * (1.0f - Math::smoothstep(0.09f, 0.91f, distance));
					albedo += 0.10f * (1.0f - Math::smoothstep(0.0f, 0.19f, Math::abs(distance - 0.92f)));
				}
			}
			data[y * size + x] = byte_channel(albedo);
		}
	}
	return texture_from_pixels(size, size, Image::FORMAT_R8, pixels);
}

} // namespace

Ref<ShaderMaterial> create_crimson_sky_material() {
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(SKY_SHADER);
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(shader);
	material->set_shader_parameter(SNAME("star_map"), make_star_map());
	material->set_shader_parameter(SNAME("lunar_surface"), make_lunar_surface(false));
	material->set_shader_parameter(SNAME("second_lunar_surface"), make_lunar_surface(true));
	material->set_shader_parameter(SNAME("default_cloud_density"), make_cloud_density());
	return material;
}

void update_crimson_sky_material(const Ref<ShaderMaterial> &p_material, const CrimsonSkyState &p_state) {
	ERR_FAIL_COND(p_material.is_null());
	const auto set_uniform = [&](const StringName &p_name, const Variant &p_value) {
		if (p_material->get_shader_parameter(p_name) != p_value) {
			p_material->set_shader_parameter(p_name, p_value);
		}
	};
	set_uniform(SNAME("sky_top"), p_state.sky_top);
	set_uniform(SNAME("sky_horizon"), p_state.sky_horizon);
	set_uniform(SNAME("sun_color"), p_state.sun_color);
	set_uniform(SNAME("sun_direction"), p_state.sun_direction.normalized());
	set_uniform(SNAME("sun_disc_direction"), p_state.sun_disc_direction.normalized());
	set_uniform(SNAME("sun_energy"), MAX(0.0f, p_state.sun_energy));
	set_uniform(SNAME("sun_disc_color"), p_state.sun_disc_color);
	set_uniform(SNAME("sun_glare_color"), p_state.sun_glare_color);
	set_uniform(SNAME("sun_disc_visibility"), CLAMP(p_state.sun_disc_visibility, 0.0f, 1.0f));
	set_uniform(SNAME("sun_glare_strength"), CLAMP(p_state.sun_glare_strength, 0.0f, 1.0f));
	set_uniform(SNAME("use_celestial_timing"), p_state.use_celestial_timing);
	set_uniform(SNAME("moon_color"), p_state.moon_color);
	set_uniform(SNAME("second_moon_color"), p_state.second_moon_color);
	set_uniform(SNAME("moon_direction"), p_state.moon_direction.normalized());
	set_uniform(SNAME("second_moon_direction"), p_state.second_moon_direction.normalized());
	set_uniform(SNAME("moon_parameters"), Vector3(Math::fposmod(p_state.moon_phase, 1.0f),
			CLAMP(p_state.moon_visibility, 0.0f, 1.0f), CLAMP(p_state.moon_angular_radius, 0.001f, 0.14f)));
	set_uniform(SNAME("second_moon_parameters"), Vector3(Math::fposmod(p_state.second_moon_phase, 1.0f),
			CLAMP(p_state.second_moon_visibility, 0.0f, 1.0f), CLAMP(p_state.second_moon_angular_radius, 0.001f, 0.14f)));
	set_uniform(SNAME("stars_visibility"), CLAMP(p_state.stars_visibility, 0.0f, 1.0f));
	set_uniform(SNAME("stars_color"), p_state.stars_color);
	set_uniform(SNAME("star_rotation"), p_state.star_rotation);
	set_uniform(SNAME("cloud_transition"), CLAMP(p_state.cloud_transition, 0.0f, 1.0f));

	for (int layer_index = 0; layer_index < 2; ++layer_index) {
		const CrimsonSkyState::CloudLayer &layer = p_state.cloud_layers[layer_index];
		const bool high = layer_index == 1;
		set_uniform(high ? SNAME("high_cloud_from_texture") : SNAME("low_cloud_from_texture"), layer.from_texture);
		set_uniform(high ? SNAME("high_cloud_to_texture") : SNAME("low_cloud_to_texture"), layer.to_texture);
		set_uniform(high ? SNAME("high_cloud_textures") : SNAME("low_cloud_textures"),
				int(layer.from_texture.is_valid()) | (int(layer.to_texture.is_valid()) << 1));
		set_uniform(high ? SNAME("high_cloud_parameters") : SNAME("low_cloud_parameters"),
				Vector4(CLAMP(layer.from_coverage, 0.0f, 1.0f), CLAMP(layer.to_coverage, 0.0f, 1.0f),
						CLAMP(layer.opacity, 0.0f, 1.0f), MAX(layer.scale, 0.001f)));
		set_uniform(high ? SNAME("high_cloud_offsets") : SNAME("low_cloud_offsets"),
				Vector4(layer.from_offset.x, layer.from_offset.y, layer.to_offset.x, layer.to_offset.y));
		set_uniform(high ? SNAME("high_cloud_tint") : SNAME("low_cloud_tint"), layer.tint);
	}
}
