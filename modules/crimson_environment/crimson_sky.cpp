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

#include "crimson_stellar_maps.h"

#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/math/vector4.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/shader.h"

namespace {

const char *const SKY_SHADER = R"SKY(
shader_type sky;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
render_mode use_half_res_pass, disable_fog;
#else
render_mode disable_fog;
#endif

uniform vec4 sky_top : source_color = vec4(0.26, 0.52, 0.85, 1.0);
uniform vec4 sky_lower : source_color = vec4(0.44, 0.63, 0.86, 1.0);
uniform vec4 sky_horizon : source_color = vec4(0.60, 0.74, 0.87, 1.0);
uniform float layered_atmosphere = 0.0;
uniform vec4 sun_color : source_color = vec4(1.0, 0.95, 0.86, 1.0);
uniform vec3 sun_direction = vec3(0.0, 1.0, 0.0);
uniform vec3 sun_disc_direction = vec3(0.0, 1.0, 0.0);
uniform float sun_energy = 1.0;
uniform vec4 sun_disc_color : source_color = vec4(1.0, 0.95, 0.86, 1.0);
uniform vec4 sun_glare_color : source_color = vec4(0.0, 0.0, 0.0, 1.0);
uniform float sun_disc_visibility = 1.0;
uniform float sun_disc_radius = 0.00469;
uniform float sun_glare_strength = 0.0;
uniform float sun_glare_scale = 1.0;
uniform bool use_celestial_timing = false;
uniform vec4 moon_color : source_color = vec4(0.87, 0.90, 1.0, 1.0);
uniform vec4 second_moon_color : source_color = vec4(0.96, 0.84, 0.75, 1.0);
uniform vec3 moon_direction = vec3(0.0, -1.0, 0.0);
uniform vec3 second_moon_direction = vec3(0.0, -1.0, 0.0);
// Phase (zero is new), visibility and angular radius in radians.
uniform vec3 moon_parameters = vec3(0.5, 0.0, 0.012);
uniform vec3 second_moon_parameters = vec3(0.5, 0.0, 0.008);
uniform vec2 lunar_mask_opacity = vec2(0.0);
uniform float stars_visibility = 0.0;
uniform vec4 stars_color : source_color = vec4(1.0);
uniform float star_rotation = 0.0;
uniform samplerCube star_map : filter_linear_mipmap, repeat_disable;
uniform samplerCube galaxy_map : filter_linear_mipmap, repeat_disable;
uniform sampler2D lunar_surface : filter_linear_mipmap, repeat_disable;
uniform sampler2D second_lunar_surface : filter_linear_mipmap, repeat_disable;

uniform float cloud_transition = 0.0;
uniform int cloud_layer_count = 0;
uniform sampler2DArray cloud_texture_array : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 cloud_slices[32];
uniform vec4 cloud_parameters[32];
uniform vec2 cloud_offsets[32];
uniform vec4 cloud_tints[32];
uniform vec4 cloud_from_projections[32];
uniform vec4 cloud_to_projections[32];
uniform vec4 cloud_bands[32];

vec3 sky_to_linear(vec3 color) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return mix(pow((max(color, vec3(0.0)) + 0.055) / 1.055, vec3(2.4)), color / 12.92, lessThanEqual(color, vec3(0.04045)));
#else
	return color;
#endif
}

vec3 sky_from_linear(vec3 color) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return mix(1.055 * pow(max(color, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, color * 12.92, lessThanEqual(color, vec3(0.0031308)));
#else
	return color;
#endif
}

float cloud_alpha(float density, float coverage) {
	float edge = mix(0.90, 0.22, coverage);
	return smoothstep(edge - 0.07, edge + 0.10, density) * smoothstep(0.0, 0.10, coverage);
}

float cloud_band(float elevation, vec2 band) {
	if (band == vec2(0.0)) {
		return 1.0;
	}
	float edge = min(0.08, (band.y - band.x) * 0.25);
	float lower = band.x > 0.0 ? smoothstep(band.x, band.x + edge, elevation) : 1.0;
	float upper = band.y < 1.0 ? 1.0 - smoothstep(band.y - edge, band.y, elevation) : 1.0;
	return lower * upper;
}

vec4 sample_cloud(vec2 chart, vec4 projection, vec2 scroll, float slice, bool rgba, float coverage, vec3 diffuse_light, vec3 scattered_light) {
	mat2 rotation = mat2(vec2(projection.z, projection.w), vec2(-projection.w, projection.z));
	vec4 texel = texture(cloud_texture_array, vec3((rotation * chart) * projection.xy + scroll, slice));
	if (rgba) {
		return texel;
	}
	float density = texel.r * texel.a;
	vec3 color = diffuse_light * (1.08 - 0.56 * density) + scattered_light * (1.3 - density);
	return vec4(color, cloud_alpha(density, coverage));
}

vec4 render_clouds(vec3 ray) {
	if (ray.y <= 0.0) {
		return vec4(0.0);
	}
	vec2 chart = ray.xz / (ray.y + 0.22);
	float horizon = smoothstep(0.0, 0.11, ray.y);
	float daylight = smoothstep(-0.16, 0.26, sun_direction.y);
	float twilight = 1.0 - smoothstep(0.05, 0.35, abs(sun_direction.y + 0.04));
	float forward_scatter = pow(max(dot(ray, sun_direction), 0.0), 11.0);
	vec3 horizon_color = sky_to_linear(sky_horizon.rgb);
	vec3 night_light = sky_to_linear(sky_top.rgb) * 1.16 + horizon_color * 0.33;
	vec3 diffuse_light = mix(night_light, mix(horizon_color, vec3(0.84, 0.86, 0.89), 0.62), daylight);
	vec3 scattered_light = sky_to_linear(sun_color.rgb) * forward_scatter * (daylight * 0.16 + twilight * 0.38);
	vec4 clouds = vec4(0.0);
	for (int slot = 0; slot < cloud_layer_count; slot++) {
		vec4 layers = cloud_slices[slot];
		vec4 parameters = cloud_parameters[slot];
		if (parameters.z <= 0.0 || max(layers.x, layers.y) < 0.0) {
			continue;
		}
		// Layer scroll is in texture UV space, independent of projection scale.
		vec2 scroll = cloud_offsets[slot];
		vec4 from_projection = cloud_from_projections[slot];
		vec4 to_projection = cloud_to_projections[slot];
		vec4 bands = cloud_bands[slot];
		float from_weight = (1.0 - cloud_transition) * cloud_band(ray.y, bands.xy);
		float to_weight = cloud_transition * cloud_band(ray.y, bands.zw);
		vec4 from = vec4(0.0);
		vec4 to = vec4(0.0);
		if (from_weight > 0.0 && layers.x >= 0.0 && (layers.z > 0.5 || parameters.x >= 0.0001)) {
			from = sample_cloud(chart, from_projection, scroll, layers.x, layers.z > 0.5, parameters.x, diffuse_light, scattered_light);
		} else {
			from_weight = 0.0;
		}
		if (to_weight > 0.0 && layers.y >= 0.0 && (layers.w > 0.5 || parameters.y >= 0.0001)) {
			to = sample_cloud(chart, to_projection, scroll, layers.y, layers.w > 0.5, parameters.y, diffuse_light, scattered_light);
		} else {
			to_weight = 0.0;
		}
		float total_weight = from_weight + to_weight;
		if (total_weight <= 0.0) {
			continue;
		}
		vec4 layer = from * from_weight + to * to_weight;
		// Horizon masks scale opacity without darkening the color a second time.
		layer.rgb /= total_weight;
		float alpha = clamp(layer.a * parameters.z * horizon, 0.0, 1.0);
		clouds += (1.0 - clouds.a) * vec4(layer.rgb * cloud_tints[slot].rgb * alpha, alpha);
		if (clouds.a >= 0.999) {
			break;
		}
	}
	return clouds;
}

vec3 render_layered_atmosphere(float height) {
	float elevation = max(height, 0.0);
	// The lower color is strongest around 19 degrees. The horizon and upper
	// colors overlap it on either side, with a mild increase in total radiance.
	float lower = smoothstep(0.036, 0.315, elevation);
	lower += 0.32 * lower * (1.0 - lower);
	float upper = clamp(1.031 * (1.0 - exp(-pow(max(elevation - 0.31, 0.0) / 0.29, 1.45))), 0.0, 1.0);
	float overlap = 1.0 + 0.32 * (lower * (1.0 - lower) * (1.0 - upper) + upper * (1.0 - upper));
	vec3 color = mix(sky_to_linear(sky_horizon.rgb), sky_to_linear(sky_lower.rgb), lower);
	color = mix(color, sky_to_linear(sky_top.rgb), upper) * overlap;
	return color * mix(1.0, 0.39, smoothstep(0.0, 0.88, -height));
}

vec3 render_atmosphere(vec3 ray) {
	if (layered_atmosphere >= 1.0) {
		return sky_from_linear(render_layered_atmosphere(ray.y));
	}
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
	if (layered_atmosphere > 0.0) {
		return sky_from_linear(mix(sky_to_linear(atmosphere), render_layered_atmosphere(ray.y), layered_atmosphere));
	}
	return atmosphere;
}

float lunar_silhouette(float angle_cosine, float radius_cosine) {
	float edge = max(fwidth(angle_cosine) * 0.48, 0.0000015);
	return smoothstep(radius_cosine - edge, radius_cosine + edge, angle_cosine);
}

vec3 render_stars(vec3 ray) {
	if (stars_visibility <= 0.0 || ray.y <= 0.0 || !any(greaterThan(stars_color.rgb, vec3(0.0)))) {
		return vec3(0.0);
	}
	// The reference mask draws to depth before the stars with color writes disabled.
	// Positive orbit/clock opacity enables the silhouette; the lit phase is independent.
	float moon_mask = 0.0;
	if (lunar_mask_opacity.x > 0.0) {
		moon_mask = lunar_silhouette(dot(ray, moon_direction), cos(moon_parameters.z));
	}
	if (lunar_mask_opacity.y > 0.0) {
		moon_mask = max(moon_mask, lunar_silhouette(dot(ray, second_moon_direction), cos(second_moon_parameters.z)));
	}
	vec3 pole = use_celestial_timing ? vec3(0.0, 1.0, 0.0) : normalize(vec3(0.0, 0.83, 0.56));
	float angle_sine = sin(star_rotation);
	float angle_cosine = cos(star_rotation);
	vec3 celestial_ray = ray * angle_cosine + cross(pole, ray) * angle_sine +
		pole * dot(pole, ray) * (1.0 - angle_cosine);
	vec3 stars = texture(star_map, celestial_ray).rgb * 1.4 + texture(galaxy_map, celestial_ray).rgb;
	return stars * sky_to_linear(stars_color.rgb) * stars_visibility * smoothstep(0.0, 0.24, ray.y) * (1.0 - moon_mask);
}

vec3 draw_sun(vec3 atmosphere, vec3 ray, float glare_scale) {
	float angle_cosine = dot(ray, sun_disc_direction);
	if (use_celestial_timing) {
		if (sun_disc_visibility <= 0.0 || angle_cosine <= 0.0) {
			return atmosphere;
		}
		// Tangent-plane coordinates scale with the solar distance. Glare is an
		// independently tinted lens profile, with wider horizontal coverage.
		vec3 right = normalize(cross(vec3(0.0, 1.0, 0.0), sun_disc_direction));
		vec3 up = cross(sun_disc_direction, right);
		vec2 offset = vec2(dot(ray, right), dot(ray, up)) / (angle_cosine * tan(sun_disc_radius));
		float radius = length(offset);
		float edge = max(fwidth(radius) * 0.5, 0.001);
		float core = 1.0 - smoothstep(1.0 - edge, 1.0 + edge, radius);
		float halo_radius = radius / 2.5;
		float surround = exp2(-halo_radius * halo_radius) * (1.0 - smoothstep(1.5, 6.9, radius));
		float body = (0.35 * core + 0.65 * surround) * 1.65 * sun_disc_visibility;
		float glare = 0.0;
		if (glare_scale >= 0.25) {
			vec2 glare_offset = offset / (vec2(10.81, 5.728) * glare_scale);
			glare = exp2(-dot(glare_offset, glare_offset)) * sun_glare_strength;
		}
		return sky_from_linear(sky_to_linear(atmosphere) + sky_to_linear(sun_disc_color.rgb) * body +
				sky_to_linear(sun_glare_color.rgb) * glare);
	}
	float edge = max(fwidth(angle_cosine) * 0.50, 0.0000010);
	float disk = smoothstep(0.999989 - edge, 0.999989 + edge, angle_cosine);
	float strength = 2.1 + min(sun_energy, 4.0) * 3.5;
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
	float disk = lunar_silhouette(angle_cosine, radius_cosine);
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

vec3 composite_sky(vec3 ray, vec4 clouds, float glare_scale) {
	vec3 atmosphere = sky_from_linear(sky_to_linear(render_atmosphere(ray)) + render_stars(ray));
	atmosphere = draw_sun(atmosphere, ray, glare_scale);
	atmosphere = draw_moon(atmosphere, ray, moon_direction, moon_color.rgb, moon_parameters, lunar_surface);
	atmosphere = draw_moon(atmosphere, ray, second_moon_direction, second_moon_color.rgb, second_moon_parameters, second_lunar_surface);
	return sky_from_linear(sky_to_linear(atmosphere) * (1.0 - clouds.a) + clouds.rgb);
}

void sky() {
	vec3 ray = normalize(EYEDIR);
	// World radiance stays independent of occlusion from the current camera.
	float glare_scale = AT_CUBEMAP_PASS ? 1.0 : sun_glare_scale;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
	if (AT_HALF_RES_PASS) {
		vec4 clouds = render_clouds(ray);
		COLOR = clouds.rgb;
		ALPHA = clouds.a;
	} else {
		COLOR = composite_sky(ray, HALF_RES_COLOR, glare_scale);
	}
#else
	// Compatibility has no half-res sky draw. Mobile's half-res target only has two bits of alpha.
	COLOR = composite_sky(ray, render_clouds(ray), glare_scale);
#endif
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
	const CrimsonStellarMaps maps = get_crimson_stellar_maps();
	material->set_shader_parameter(SNAME("star_map"), maps.stars);
	material->set_shader_parameter(SNAME("galaxy_map"), maps.galaxy);
	material->set_shader_parameter(SNAME("lunar_surface"), make_lunar_surface(false));
	material->set_shader_parameter(SNAME("second_lunar_surface"), make_lunar_surface(true));
	return material;
}

void update_crimson_sky_material(const Ref<ShaderMaterial> &p_material, const CrimsonSkyState &p_state, CrimsonCloudTextures &r_cloud_textures) {
	ERR_FAIL_COND(p_material.is_null());
	const auto set_uniform = [&](const StringName &p_name, const Variant &p_value) {
		if (p_material->get_shader_parameter(p_name) != p_value) {
			p_material->set_shader_parameter(p_name, p_value);
		}
	};
	set_uniform(SNAME("sky_top"), p_state.sky_top);
	set_uniform(SNAME("sky_lower"), p_state.sky_lower);
	set_uniform(SNAME("sky_horizon"), p_state.sky_horizon);
	set_uniform(SNAME("layered_atmosphere"), p_state.layered_atmosphere);
	set_uniform(SNAME("sun_color"), p_state.sun_color);
	set_uniform(SNAME("sun_direction"), p_state.sun_direction.normalized());
	set_uniform(SNAME("sun_disc_direction"), p_state.sun_disc_direction.normalized());
	set_uniform(SNAME("sun_energy"), MAX(0.0f, p_state.sun_energy));
	set_uniform(SNAME("sun_disc_color"), p_state.sun_disc_color);
	set_uniform(SNAME("sun_glare_color"), p_state.sun_glare_color);
	set_uniform(SNAME("sun_disc_visibility"), CLAMP(p_state.sun_disc_visibility, 0.0f, 1.0f));
	set_uniform(SNAME("sun_disc_radius"), p_state.sun_disc_radius);
	set_uniform(SNAME("sun_glare_strength"), CLAMP(p_state.sun_glare_strength, 0.0f, 1.0f));
	set_uniform(SNAME("use_celestial_timing"), p_state.use_celestial_timing);
	set_uniform(SNAME("moon_color"), p_state.moon_color);
	set_uniform(SNAME("second_moon_color"), p_state.second_moon_color);
	set_uniform(SNAME("moon_direction"), p_state.moon_direction.normalized());
	set_uniform(SNAME("second_moon_direction"), p_state.second_moon_direction.normalized());
	set_uniform(SNAME("moon_parameters"), Vector3(Math::fposmod(p_state.moon_phase, 1.0f),
			CLAMP(p_state.moon_visibility, 0.0f, 1.0f), CLAMP(p_state.moon_angular_radius, 0.001f, 0.25f)));
	set_uniform(SNAME("second_moon_parameters"), Vector3(Math::fposmod(p_state.second_moon_phase, 1.0f),
			CLAMP(p_state.second_moon_visibility, 0.0f, 1.0f), CLAMP(p_state.second_moon_angular_radius, 0.001f, 0.25f)));
	set_uniform(SNAME("lunar_mask_opacity"), p_state.lunar_mask_opacity);
	set_uniform(SNAME("stars_visibility"), CLAMP(p_state.stars_visibility, 0.0f, 1.0f));
	set_uniform(SNAME("stars_color"), p_state.stars_color);
	set_uniform(SNAME("star_rotation"), p_state.star_rotation);
	set_uniform(SNAME("cloud_transition"), CLAMP(p_state.cloud_transition, 0.0f, 1.0f));

	PackedVector4Array slices;
	const Ref<Texture2DArray> atlas = r_cloud_textures.update(p_state, slices);
	set_uniform(SNAME("cloud_layer_count"), p_state.cloud_layer_count);
	set_uniform(SNAME("cloud_texture_array"), atlas);
	set_uniform(SNAME("cloud_slices"), slices);
	if (p_state.cloud_layer_count == 0) {
		return;
	}

	const int capacity = CrimsonSkyState::MAX_CLOUD_LAYERS;
	PackedVector4Array parameters;
	PackedVector2Array offsets;
	PackedVector4Array tints;
	PackedVector4Array from_projections;
	PackedVector4Array to_projections;
	PackedVector4Array bands;
	parameters.resize(capacity);
	offsets.resize(capacity);
	tints.resize(capacity);
	from_projections.resize(capacity);
	to_projections.resize(capacity);
	bands.resize(capacity);
	for (int i = 0; i < p_state.cloud_layer_count; ++i) {
		const CrimsonSkyState::CloudLayer &layer = p_state.cloud_layers[i];
		parameters.set(i, Vector4(layer.from_coverage, layer.to_coverage, layer.opacity, 0.0));
		offsets.set(i, layer.offset);
		const Color tint = layer.tint.srgb_to_linear();
		tints.set(i, Vector4(tint.r, tint.g, tint.b, 1.0));
		from_projections.set(i, layer.from_projection);
		to_projections.set(i, layer.to_projection);
		bands.set(i, Vector4(layer.from_band.x, layer.from_band.y, layer.to_band.x, layer.to_band.y));
	}
	set_uniform(SNAME("cloud_parameters"), parameters);
	set_uniform(SNAME("cloud_offsets"), offsets);
	set_uniform(SNAME("cloud_tints"), tints);
	set_uniform(SNAME("cloud_from_projections"), from_projections);
	set_uniform(SNAME("cloud_to_projections"), to_projections);
	set_uniform(SNAME("cloud_bands"), bands);
}
