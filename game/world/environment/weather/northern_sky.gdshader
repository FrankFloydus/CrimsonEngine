shader_type sky;
render_mode use_half_res_pass, disable_fog;

uniform bool source_weather_grade = false;

// The climate controller supplies the time-of-day palette.
uniform vec3 zenith_color = vec3(0.075, 0.245, 0.46);
uniform vec3 sky_lower_color = vec3(0.25, 0.43, 0.58);
uniform vec3 horizon_color = vec3(0.48, 0.64, 0.74);
uniform vec3 cloud_lit_color = vec3(1.05, 1.04, 0.98);
uniform vec3 cloud_shade_color = vec3(0.28, 0.34, 0.42);
uniform vec3 sun_color = vec3(1.0, 0.91, 0.75);
uniform vec3 sun_disc_color = vec3(1.0, 0.91, 0.75);
uniform vec3 sun_glare_color = vec3(1.0, 0.91, 0.75);
uniform vec3 star_tint = vec3(1.0);
uniform vec3 moon_glare_color = vec3(0.14, 0.17, 0.21);
uniform vec3 sky_static_tint = vec3(1.0);
uniform vec3 lower_cloud_tint = vec3(1.0);
uniform vec3 broad_cloud_tint = vec3(1.0);
uniform float broad_cloud_opacity : hint_range(0.0, 1.0) = 1.0;
uniform vec2 broad_wind_offset = vec2(0.0);
uniform vec3 upper_cloud_tint = vec3(1.0);
uniform vec3 bank_cloud_tint = vec3(1.0);
uniform vec3 distant_bank_tint = vec3(1.0);
uniform vec3 fill_cloud_tint = vec3(1.0);
uniform float fill_cloud_opacity : hint_range(0.0, 1.0) = 0.5;
uniform float glare_amount = 1.0;
uniform float volume_scattering_strength = 1.0;
uniform float volume_scattering_g = 0.45;
uniform vec3 solar_direction = vec3(0.58, 0.52, -0.63);
uniform vec3 moon_direction = vec3(-0.41, 0.36, -0.84);
uniform vec3 secondary_moon_direction = vec3(-0.15, 0.48, -0.86);
uniform float low_cover : hint_range(0.0, 1.0) = 0.30;
uniform float high_cover : hint_range(0.0, 1.0) = 0.28;
uniform float cloud_feature_size : hint_range(0.35, 3.0) = 1.0;
// Time-of-day opacity for the main deck, high cirrus and low banks.
uniform vec3 layer_opacity = vec3(1.0);
uniform float storminess : hint_range(0.0, 1.0) = 0.0;
uniform float snowiness : hint_range(0.0, 1.0) = 0.0;
uniform float mist : hint_range(0.0, 1.0) = 0.04;
uniform float atmospheric_depth : hint_range(0.0, 1.0) = 1.0;
uniform float night_amount : hint_range(0.0, 1.0) = 0.0;
uniform float star_clock_alpha : hint_range(0.0, 1.0) = 0.0;
uniform float moon_phase : hint_range(0.0, 1.0) = 0.42;
uniform float secondary_moon_phase : hint_range(0.0, 1.0) = 0.65;
uniform float star_rotation = 0.0;
uniform float aurora_amount : hint_range(0.0, 1.0) = 0.0;
uniform vec3 lightning_direction = vec3(0.4, 0.45, -0.80);
uniform float lightning_flash : hint_range(0.0, 1.0) = 0.0;
uniform vec3 lightning_tint = vec3(1.0);
// Pattern seed, visible fraction and angular size from the active thunder event.
uniform vec3 lightning_bolt = vec3(0.0);
// Accumulated horizontal wind travel, in repeats of the weather volume.
uniform vec2 wind_offset = vec2(0.0);
uniform vec2 high_wind_offset = vec2(0.0);
uniform vec2 scud_wind_offset = vec2(0.0);
uniform sampler3D cloud_field : repeat_enable, filter_linear;

// Grayscale optical fields, sampled without a display-color conversion.
group_uniforms CloudTextures;
uniform sampler2D overcast_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D snow_ceiling_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scud_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D fair_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D cirrus_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D horizon_texture : repeat_enable, filter_linear_mipmap_anisotropic;
group_uniforms;

vec2 sky_mesh_lookup_coordinates(float azimuth, float elevation) {
	// Angular map bounds match the bake and include the horizon skirt.
	return vec2(azimuth / TAU + 0.5, (elevation + 0.18) / (PI * 0.5 + 0.18));
}

vec4 sky_mesh_sample(sampler2DArray directions, vec2 lookup, int layer) {
	vec4 mesh = textureLod(directions, vec3(lookup, float(layer)), 0.0);
	// Correct the UV contribution when filtering into empty texels at a mesh edge.
	mesh.xy /= max(mesh.z, 0.0001);
	return mesh;
}

#include "res://world/environment/weather/celestial_sky.gdshaderinc"
#include "res://world/environment/weather/eclipse_sky.gdshaderinc"
#include "res://world/environment/weather/blood_moon_sky.gdshaderinc"
#include "res://world/environment/weather/weather_depth.gdshaderinc"

// Stereographic coordinates cover the whole upper hemisphere with one smooth disk.
// The two local axes have equal angular scale, including at the horizon and zenith.
vec2 dome_position(vec3 ray) {
	return ray.xz / ((1.0 + max(ray.y, -0.06)) * cloud_feature_size);
}

// RGB is the radiance added by the layer. Alpha is the light left behind it.
vec4 cloud_layer(vec3 radiance, float opacity) {
	float alpha = clamp(opacity, 0.0, 1.0);
	return vec4(radiance * alpha, 1.0 - alpha);
}

vec4 over(vec4 front, vec4 back) {
	return vec4(front.rgb + back.rgb * front.a, front.a * back.a);
}

#include "res://world/environment/weather/atmospheric_cloud_decks.gdshaderinc"

// The high, translucent sheet has its own velocity and opacity. Both open skies
// and gaps in the lower decks reveal it.
vec4 upper_deck(vec2 dome, float elevation, float closed) {
	vec2 uv = dome * 1.12 - high_wind_offset + vec2(0.72, 0.49);
	vec4 ice = vec4(0.0, 0.0, 0.0, 1.0);
	vec4 sheet = ice;
	if (closed < 1.0) {
		float veil = texture(cirrus_texture, uv).r;
		float amount = smoothstep(0.22 - 0.15 * high_cover, 0.78 - 0.25 * high_cover, veil);
		float opacity = amount * (0.17 + 0.43 * high_cover) * layer_opacity.y;
		vec3 light = mix(cloud_shade_color, cloud_lit_color, 0.78) * upper_cloud_tint;
		ice = cloud_layer(mix(light, horizon_color, exp(-elevation * 7.0) * 0.64), opacity);
	}
	if (closed > 0.0) {
		float body = texture(overcast_texture, uv).r;
		vec3 light = mix(cloud_shade_color, cloud_lit_color,
				clamp(0.22 + 0.44 * (body - 0.50), 0.04, 0.54));
		float upper_cap = smoothstep(0.35, 0.51, elevation);
		sheet = cloud_layer(light * upper_cloud_tint, layer_opacity.y * upper_cap * (0.92 + 0.07 * body));
	}
	return mix(ice, sheet, closed);
}

// A fair-weather field supplies both the silhouette and the illumination within each
// body. An area-averaged sample keeps thin fringes attached to their parent cloud.
vec4 cumuli(vec2 dome, vec3 ray, vec3 light_direction, float flash) {
	vec2 uv = dome * 1.10 - wind_offset + vec2(0.19, 0.47);
	float body = texture(fair_texture, uv).r;
	float cluster = textureLod(fair_texture, uv, 5.0).r;
	float cover = mix(0.75, 0.04, low_cover);
	float silhouette = smoothstep(cover - 0.08, cover + 0.06, body * 0.58 + cluster * 0.42);
	float edge = smoothstep(0.01, 0.18, body);
	float sunward = texture(fair_texture, uv + light_direction.xz * 0.012).r;
	float light = clamp(0.13 + body * 0.78 + (body - sunward) * 0.35, 0.10, 0.98);
	vec3 color = mix(cloud_shade_color * 0.77, cloud_lit_color * 0.91, light);
	float rim = pow(max(dot(ray, light_direction), 0.0), 10.0) * (1.0 - smoothstep(0.25, 0.78, body));
	color += (cloud_lit_color * 0.29 + sun_color * 0.04) * rim;
	color *= lower_cloud_tint;
	color += lightning_tint * vec3(1.20, 1.40, 1.72) * flash * (0.3 + 0.7 * body);
	return cloud_layer(color, silhouette * edge * layer_opacity.x);
}

// Tonal features in the photographed-style field describe a single cloud base.
// Read illumination and optical depth from the same drifting coordinates so its
// folds, highlights and shadows stay registered as the wind moves them.
vec4 closed_sheet(vec2 dome, vec3 light_direction, float fog, float rain, float flash) {
	vec2 uv = dome * 1.16 - wind_offset + vec2(0.22, 0.43);
	float snow_mix = smoothstep(0.12, 0.95, snowiness);
	vec2 snow_uv = dome * 1.42 - wind_offset + vec2(0.34, 0.12);
	float base_light = mix(texture(overcast_texture, uv).r, texture(snow_ceiling_texture, snow_uv).r, snow_mix);
	vec2 sun_offset = light_direction.xz * 0.014;
	float sunward = mix(texture(overcast_texture, uv + sun_offset).r,
			texture(snow_ceiling_texture, snow_uv + sun_offset).r, snow_mix);
	// Light transmits through thin parts of the deck. A smooth response preserves
	// shadow detail even in its thickest pockets. Snow receives more diffuse fill.
	float transmission = 0.160 * exp2((base_light - 0.50) * mix(2.55 + 0.65 * rain, 1.0, fog));
	transmission += (base_light - sunward) * 0.075;
	transmission = mix(transmission, 0.10 + 0.23 * base_light, snow_mix);
	transmission = mix(transmission, 0.065 + 0.49 * base_light, night_amount * 0.82);
	vec3 underside = cloud_shade_color * vec3(0.85, 0.96, 1.07);
	vec3 diffuse = cloud_lit_color;
	vec3 sheet = mix(underside, diffuse, transmission) * lower_cloud_tint;
	sheet += lightning_tint * vec3(1.20, 1.40, 1.72) * flash * (0.30 + 0.40 * base_light);
	float opacity = mix(0.945 - 0.15 * base_light, 0.973 - 0.07 * base_light, snow_mix) * layer_opacity.x;
	return cloud_layer(sheet, opacity);
}

// Separate low cloud fragments travel below the main sheet. The same textured
// fragment supplies its opacity and its shading, right down to the wispy edges.
vec4 scud_fragments(vec2 dome, float elevation, float fog, float rain, float flash, float closed) {
	vec2 uv = dome * 1.44 - broad_wind_offset + vec2(0.63, 0.11);
	float bank = texture(scud_texture, uv).r;
	float density = smoothstep(0.06, 0.72, bank);
	float storm = (0.30 + 0.26 * rain - 0.065 * snowiness) * (1.0 - 0.70 * fog);
	float broad_band = 1.0 - smoothstep(0.52, 0.684, elevation);
	float opacity = mix(0.10 + 0.15 * low_cover, storm, closed) * density * broad_cloud_opacity * broad_band;
	float light = mix(0.29, 0.047, smoothstep(0.12, 0.90, bank));
	vec3 color = mix(cloud_shade_color * vec3(0.81, 0.91, 1.01), cloud_lit_color, light) * broad_cloud_tint;
	color += lightning_tint * vec3(1.20, 1.40, 1.72) * flash * (0.21 + 0.20 * bank);
	return cloud_layer(color, opacity);
}

// The horizon art shows the sides of distant banks. Only longitude repeats;
// five complete wraps meet at north. Gradients across that seam are taken
// from the unit bearing itself so texture filtering sees continuous motion.
vec4 distant_banks(vec2 bearing, float elevation, float closed, float fog) {
	float size = clamp(cloud_feature_size, 0.55, 1.80);
	// Distance and gaps vary around the skyline. The circular sample stays continuous at north.
	float cluster = texture(scud_texture, bearing * 0.61 - scud_wind_offset + vec2(0.24, 0.81)).r;
	float top = (0.16 + 0.09 * storminess) * sqrt(size) * (0.74 + 0.75 * cluster);
	float longitude = atan(bearing.x, -bearing.y);
	vec2 uv = vec2(longitude * (5.0 / TAU) - dot(scud_wind_offset, vec2(0.72, 0.27)),
			clamp(1.0 - elevation / top, 0.002, 0.998));
	vec2 tangent = vec2(-bearing.y, bearing.x) * (5.0 / TAU);
	float bank = textureGrad(horizon_texture, uv,
			vec2(dot(tangent, dFdx(bearing)), dFdx(uv.y)),
			vec2(dot(tangent, dFdy(bearing)), dFdy(uv.y))).r;
	float edge = smoothstep(0.012, 0.05, elevation) * (1.0 - smoothstep(0.78 * top, top, elevation));
	float opacity = smoothstep(0.025, 0.70, bank) * edge * layer_opacity.z
			* smoothstep(0.025, 0.50, cluster) * (0.35 + 0.34 * low_cover) * (1.0 - 0.60 * closed) * (1.0 - 0.80 * fog);
	vec3 bank_color = mix(cloud_shade_color * distant_bank_tint, cloud_lit_color * bank_cloud_tint, 0.17 + 0.31 * bank);
	return cloud_layer(mix(horizon_color, bank_color, 0.53), opacity);
}

vec4 cloud_decks(vec3 ray, vec3 sun) {
	vec2 dome = dome_position(ray);
	float elevation = max(ray.y, 0.0);
	float rain = smoothstep(0.26, 0.76, storminess) * (1.0 - snowiness);
	float fog = smoothstep(0.48, 0.88, mist) * (1.0 - max(storminess, snowiness));
	float closed = smoothstep(0.58, 0.91, low_cover)
			* max(smoothstep(0.12, 0.52, max(storminess, snowiness)), fog);
	vec3 light_direction = mix(sun, normalize(moon_direction), night_amount);
	float flash = cloud_lightning_flash(ray, clamp(dot(wet_cloud_profiles, vec4(1.0)), 0.0, 1.0));
	vec4 clear_layer = vec4(0.0, 0.0, 0.0, 1.0);
	vec4 storm_layer = clear_layer;
	if (closed < 1.0) {
		clear_layer = cumuli(dome, ray, light_direction, flash);
	}
	if (closed > 0.0) {
		storm_layer = closed_sheet(dome, light_direction, fog, rain, flash);
	}
	vec3 fill_color = mix(cloud_shade_color, cloud_lit_color, 0.12) * fill_cloud_tint;
	float horizon_fill = 1.0 - smoothstep(0.002, 0.050, elevation);
	vec4 fill = cloud_layer(fill_color, mix(0.18, 1.0, closed) * fill_cloud_opacity * horizon_fill);
	vec4 clouds = over(mix(clear_layer, storm_layer, closed), upper_deck(dome, elevation, closed));
	if (broad_cloud_opacity > 0.001 && elevation < 0.684) {
		clouds = over(scud_fragments(dome, elevation, fog, rain, flash, closed), clouds);
	}
	clouds = over(fill, clouds);
	if (ray.y > 0.0 && elevation < 0.42) {
		vec2 bearing = normalize(ray.xz);
		clouds = over(distant_banks(bearing, elevation, closed, fog), clouds);
	}
	if (rain > 0.001 && elevation < 0.20) {
		vec2 bearing = ray.xz / max(length(ray.xz), 0.01);
		float thunder = smoothstep(0.70, 0.99, storminess);
		clouds = over(weather_rain_curtain(ray, bearing, rain, thunder, clouds.a), clouds);
	}
	// Distant suspension softens the meeting of the decks and the landscape.
	float haze = mix((0.12 + 0.72 * mist) * exp(-elevation * (4.8 - 2.0 * mist)),
			(0.26 + 0.46 * mist) * exp(-elevation * 9.5), closed);
	return over(cloud_layer(horizon_color, haze), clouds);
}

void sky() {
	vec3 ray = normalize(EYEDIR);
	vec3 sun = normalize(solar_direction);
	if (AT_HALF_RES_PASS) {
		float rain_weight = clamp(dot(wet_cloud_profiles.xy, vec2(1.0)), 0.0, 1.0);
		vec3 dry_air = sky_air_palette(ray);
		vec3 air = dry_air;
		if (source_weather_grade) {
			dry_air = source_atmosphere_background(ray, dry_air);
			air = dry_air;
		} else {
			air = mix(air, rain_sky_background(ray), rain_weight);
		}
		vec4 cloud = vec4(air, 1.0);
		if (ray.y > -0.15) {
			// Fade the half-resolution cloud pass into its backdrop before the
			// sampling limit, so the sky and its reflection share a continuous edge.
			float cloud_visibility = smoothstep(-0.15, -0.045, ray.y);
			if (source_weather_grade || cloud_active_slots > 0) {
				cloud = mix(cloud, layered_clouds(ray, dry_air), cloud_visibility);
			} else if (ray.y > -0.06) {
				vec4 fallback = cloud_decks(ray, sun);
				fallback.rgb += air * fallback.a;
				cloud = mix(cloud, fallback, smoothstep(-0.06, -0.018, ray.y));
			}
		}
		COLOR = cloud.rgb;
		ALPHA = cloud.a;
	} else {
		vec4 cloud = HALF_RES_COLOR;
		float transmittance = clamp(cloud.a, 0.0, 1.0);
		float special_star_mask;
		vec4 grotto_moon = celestial_grotto_moon(ray, AT_CUBEMAP_PASS, special_star_mask);
		vec3 celestial_light = sky_celestials(ray, sun, vec3(0.0), AT_CUBEMAP_PASS, transmittance, special_star_mask);
		vec3 composition = cloud.rgb + celestial_light * transmittance;
		vec4 eclipse = celestial_eclipse(ray, sun);
		float special_occlusion = 1.0 - (1.0 - eclipse.a) * (1.0 - grotto_moon.a);
		if (special_occlusion > 0.0) {
			vec3 air = sky_air_palette(ray);
			if (source_weather_grade) {
				air = source_atmosphere_background(ray, air);
			} else {
				float rain_weight = clamp(dot(wet_cloud_profiles.xy, vec2(1.0)), 0.0, 1.0);
				air = mix(air, rain_sky_background(ray), rain_weight);
			}
			composition -= special_occlusion * (air + celestial_light) * transmittance;
		}
		composition += (grotto_moon.rgb * (1.0 - eclipse.a) + eclipse.rgb) * transmittance;
		if (!AT_CUBEMAP_PASS) {
			composition += weather_lightning_bolt(ray, transmittance);
		}
		if (source_weather_grade) {
			composition += solar_glare(ray, sun) * (1.0 - special_occlusion);
		}
		float wet_weight = clamp(dot(wet_cloud_profiles, vec4(1.0)), 0.0, 1.0);
		COLOR = source_weather_grade ? composition : sky_horizon_close(ray, composition, wet_weight);
	}
}
