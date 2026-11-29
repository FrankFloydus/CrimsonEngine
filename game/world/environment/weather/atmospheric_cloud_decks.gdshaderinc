uniform float record_sky_scale = 0.0;

// This include is evaluated in the sky half-resolution pass. It expects
// cloud_layer() and over() from the host shader.
group_uniforms CloudTextures;
uniform sampler2DArray cloud_layer_art : source_color, repeat_enable, filter_linear_mipmap_anisotropic;
// The record pipeline filters the original normalized RGB channels directly.
uniform sampler2DArray cloud_record_art : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2DArray cloud_mesh_directions : repeat_disable, filter_linear;
uniform bool cloud_mesh_enabled = false;
uniform sampler2D worldspace_veil_art : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D worldspace_veil_trim_art : repeat_enable, filter_linear_mipmap_anisotropic;
group_uniforms;

// Active slots are sorted far to near. A slot can retain multiple artwork
// variants during a weather change. Its variants share one drifting projection.
// slot_parameters: x/y = UV translation, z = first variant, w = variant count.
// Record tracks store the texture blend weight in x. Other tracks store RGB
// premultiplied by opacity and use negative slices for wet projection.
uniform int cloud_active_slots = 0;
uniform int cloud_layer_isolate : hint_range(-1, 28) = -1;
uniform int cloud_slot_ids[29];
uniform vec4 cloud_slot_parameters[29];
// Angular bounds and sector, plus each footprint's UV aspect and projection.
uniform vec4 cloud_slot_bands[29];
uniform vec4 cloud_slot_uv_layout[29];
uniform int cloud_art_slices[80];
uniform vec4 cloud_art_tracks[80];
// The record-driven path blends artwork and the four color/opacity keys independently.
uniform vec4 cloud_record_colors[29];
// Rain, thunderstorm, snow, blizzard. The remaining transition weight is dry.
uniform vec4 wet_cloud_profiles = vec4(0.0);
uniform vec3 rain_airlight = vec3(0.0);
uniform float storm_deck_daylight : hint_range(0.0, 1.0) = 0.0;
uniform bool winter_record_optics = false;
uniform vec3 winter_air_horizon = vec3(0.0);
uniform vec3 winter_air_lower = vec3(0.0);
uniform vec3 winter_air_zenith = vec3(0.0);
uniform vec3 winter_air_fog = vec3(0.0);
uniform vec3 winter_air_sun = vec3(0.0);
uniform vec2 rain_apron_offset = vec2(0.0);
uniform float cloud_cover_bias : hint_range(-1.0, 1.0) = 0.0;

// CloudDeckState assigns these dedicated atlas slices to the wet base media.
const int WET_SCUD_SHEET = 14;
const int THUNDER_SHEET = 16;
const int THUNDER_SCUD_SHEET = 17;
const int RAIN_SLICE_OFFSET = 32;
const int CLEAR_CLOUD_SLICE_OFFSET = 64;
const int CIRRUS_SLICE = 1;
const int WORLDSPACE_VEIL = 18;
const int WORLDSPACE_VEIL_TRIM = 19;
const int MISSING_SOURCE_TEXTURE = 128;
const int CONSTANT_ALPHA_TEXTURE = 129;

vec4 constant_cloud_texel(int section) {
	// The forced Sky loader substitutes BSShader_DefNormalMap on failed reads.
	// The other selector is the uniform texel stored in Sky/Alpha.dds.
	return section == MISSING_SOURCE_TEXTURE
			? vec4(128.0, 128.0, 255.0, 255.0) / 255.0
			: vec4(0.0, 0.0, 0.0, 3.0 / 255.0);
}

float cloud_lightning_flash(vec3 ray, float wet_coverage) {
	if (lightning_flash <= 0.0001) {
		return 0.0;
	}
	float facing = clamp(dot(ray, lightning_direction), 0.0, 1.0);
	float local_flash = pow(facing, 9.0);
	// Thick wet air scatters a little of the flash across the rest of the sky.
	return lightning_flash * mix(0.055 * wet_coverage, 1.0, local_flash);
}

// Distinct elevation and azimuth envelopes preserve each shape's footprint,
// even where multiple layers use the same artwork.
float cloud_slot_envelope(int slot, vec4 band, float elevation, float azimuth, float height) {
	float lower = band.x;
	if (slot == 27 || (slot >= 8 && slot <= 10)) {
		lower -= radians(1.4);
	}
	float span = height - lower;
	float patch = 1.0;
	if (band.w < PI - 0.001) {
		float distance = abs(mod(azimuth - band.z + PI, TAU) - PI);
		patch = 1.0 - smoothstep(band.w * 0.68, band.w, distance);
	}
	float enter = smoothstep(lower, lower + clamp(span * 0.23, radians(1.1), radians(8.0)), elevation);
	float leave = 1.0 - smoothstep(height - clamp(span * 0.20, radians(1.5), radians(9.0)), height, elevation);
	if (height >= radians(89.5)) {
		leave = 1.0;
	}
	return patch * enter * leave;
}


float cloud_slot_gain(int slot) {
	if (slot <= 7) {
		return 0.60;
	}
	if (slot <= 10) {
		return 0.48;
	}
	if (slot == 11) {
		return 0.86;
	}
	if (slot <= 14) {
		return 0.58;
	}
	if (slot <= 26) {
		return 0.62;
	}
	if (slot == 27) {
		return 0.99;
	}
	return 0.83;
}

// Cloud RGB preserves the baked local relief, which is independent from alpha.
// Optical colors re-light the source through the low-frequency day/night palette.
vec3 cloud_art_lighting(vec3 artwork, float altitude, float light_alignment) {
	float luma = dot(artwork, vec3(0.2126, 0.7152, 0.0722));
	float body = smoothstep(0.08, 0.72, luma);
	float day_relief = 0.12 + body * (0.70 + 0.10 * light_alignment);
	float night_relief = 0.10 + body * 0.66;
	vec3 incident = mix(cloud_shade_color, cloud_lit_color, mix(day_relief, night_relief, night_amount));
	vec3 baked_tint = mix(vec3(1.0), artwork / max(0.09, luma), 0.34);
	vec3 lit = incident * baked_tint * (0.84 + 0.27 * body);
	lit += sun_cloud_light * body * light_alignment * (0.11 - 0.07 * night_amount);
	float distance_haze = (0.05 + 0.28 * mist) * (1.0 - smoothstep(0.02, 0.31, altitude));
	return mix(lit, horizon_color, distance_haze);
}

vec4 worldspace_veil(int section, vec2 uv, vec2 dx, vec2 dy) {
	return section == WORLDSPACE_VEIL
			? textureGrad(worldspace_veil_art, uv, dx, dy)
			: textureGrad(worldspace_veil_trim_art, uv, dx, dy);
}

vec4 dry_cloud_art(int section, vec2 uv, vec2 dx, vec2 dy) {
	if (section == WORLDSPACE_VEIL || section == WORLDSPACE_VEIL_TRIM) {
		return worldspace_veil(section, uv, dx, dy);
	}
	float layer = float(section);
	vec4 art = textureGrad(cloud_layer_art, vec3(uv, layer), dx, dy);
	if (section != CIRRUS_SLICE) {
		return art;
	}
	// The cirrus artwork has different content at its outer edges. Fade to
	// the interior of each repeat around those edges without softening the sky.
	vec2 edge = smoothstep(vec2(0.37), vec2(0.48), abs(fract(uv) - vec2(0.5)));
	const vec2 overlap = vec2(0.41, 0.39);
	if (edge.x > 0.0) {
		vec4 neighbor = textureGrad(cloud_layer_art, vec3(uv + vec2(overlap.x, 0.0), layer), dx, dy);
		art = mix(art, neighbor, edge.x);
	}
	if (edge.y > 0.0) {
		vec4 neighbor = textureGrad(cloud_layer_art, vec3(uv + vec2(0.0, overlap.y), layer), dx, dy);
		if (edge.x > 0.0) {
			vec4 corner = textureGrad(cloud_layer_art, vec3(uv + overlap, layer), dx, dy);
			neighbor = mix(neighbor, corner, edge.x);
		}
		art = mix(art, neighbor, edge.y);
	}
	return art;
}


float dry_upper_footprint(int slot, float elevation, float azimuth, float sector_offset) {
	if (slot == 3) {
		// The upper dome has side openings below its central cap.
		float side_opening = smoothstep(0.29, 0.66, abs(cos(azimuth)));
		return mix(side_opening, 1.0, smoothstep(radians(52.0), radians(71.0), elevation));
	}
	if (slot == 4 || slot == 5) {
		// The offset cirrus panels have thin flanks and a gap near the center.
		float flank = smoothstep(radians(14.0), radians(30.0), abs(sector_offset));
		return flank * (slot == 5 ? 0.44 : 0.62);
	}
	if (slot == 7) {
		return smoothstep(radians(8.0), radians(15.0), elevation);
	}
	return 1.0;
}

// Project the closed deck as an uninterrupted underside in world XZ. The soft
// denominator limits extreme footprint growth near the horizon without a cap.
vec2 wet_cloud_plane(vec3 ray, float feature_scale) {
	return ray.xz / ((0.47 + 1.05 * max(ray.y, -0.12)) * feature_scale);
}

float wet_deck_mask(int slot, float elevation, float envelope) {
	// The underside and its far base overlap through a broad band of air.
	if (slot == 27) {
		return smoothstep(radians(-3.0), radians(19.0), elevation);
	}
	if (slot == 11) {
		return pow(smoothstep(radians(20.6), radians(35.0), elevation), 0.71);
	}
	if (slot >= 8 && slot <= 10) {
		float enter = smoothstep(radians(-5.0), radians(10.0), elevation);
		float leave = 1.0 - smoothstep(radians(26.0), radians(47.0), elevation);
		return enter * leave;
	}
	return envelope;
}

// Ray intersection with a flattened shell. The shallow ceiling projects
// angular elevation faster than bearing, widening the artwork near the horizon.
vec2 storm_shell_map(vec3 ray, float axis_ratio, float uv_radius) {
	float height = max(ray.y, 0.0) / axis_ratio;
	return ray.xz * (uv_radius * inversesqrt(max(dot(ray.xz, ray.xz) + height * height, 0.00001)));
}

float storm_cloud_footprint(int slot, float elevation, float default_footprint) {
	if (slot == 27) {
		return smoothstep(radians(1.5), radians(18.8), elevation);
	}
	if (slot == 11) {
		return smoothstep(radians(20.6), radians(34.3), elevation);
	}
	if (slot >= 8 && slot <= 10) {
		return smoothstep(0.0, radians(11.5), elevation)
				* (1.0 - smoothstep(radians(27.0), radians(43.1), elevation));
	}
	return default_footprint;
}

float apron_piece_weight(int slot, vec2 bearing) {
	// The east and west parts share the apron UVs but retain their own tint.
	// Blend across the overlapping arcs without stacking their opacity.
	float side = smoothstep(0.31, 0.86, abs(bearing.x));
	if (slot == 8) {
		return 1.0 - side;
	}
	return side * (slot == 9 ? step(0.0, bearing.x) : step(bearing.x, 0.0));
}

float rain_day_light() {
	return smoothstep(0.39, 0.68, solar_direction.y);
}

float thunder_cloud_share() {
	return wet_cloud_profiles.y / max(wet_cloud_profiles.x + wet_cloud_profiles.y, 0.0001);
}

float thunder_art_share(int section) {
	return (section == THUNDER_SHEET || section == THUNDER_SCUD_SHEET) ? 1.0 : 0.0;
}

vec3 rain_sky_background(vec3 ray) {
	float gradient = mix(1.14, 0.77, smoothstep(0.05, 0.52, ray.y));
	float gain = mix(1.0, mix(0.82, 0.70, thunder_cloud_share()), rain_day_light());
	return rain_airlight * mix(gradient, 1.02, night_amount) * gain;
}

vec3 winter_sky_background(vec3 ray, vec2 profile) {
	// Use the winter records' light throughout their part of the deck.
	vec3 sky = sky_air_palette_with_offsets(ray, 0.0);
	if (winter_record_optics) {
		float elevation = clamp(ray.y - celestial_horizon(), 0.0, 1.0);
		vec3 weights = celestial_palette_weights(degrees(asin(elevation)));
		vec3 color = weights.x * winter_air_horizon + weights.y * winter_air_lower + weights.z * winter_air_zenith;
		sky = mix(celestial_style_palette(color, elevation, sky_style.x),
				celestial_style_palette(color, elevation, sky_style.y), sky_style.z);
	}
	vec3 fog = winter_record_optics ? winter_air_fog : sky_horizon_fog;
	vec3 snow = sky * mix(vec3(0.59, 0.60, 0.62), vec3(0.82, 0.84, 0.86), night_amount);
	vec3 storm = mix(sky + fog * 0.25, sky * vec3(0.54, 0.52, 0.52), night_amount);
	return snow * profile.x + storm * profile.y;
}

vec4 wet_cloud_relief(int section, vec4 artwork, vec2 uv, vec2 dx, vec2 dy, float strength) {
	// A finer moving field erodes only the thin margins. Denser regions keep
	// the shape of the main cloud while picking up smaller lighting features.
	// Both detail axes repeat with the base UV when the motion wraps by a tile.
	const vec2 detail_scale = vec2(3.0, 2.0);
	vec4 detail = textureGrad(cloud_layer_art, vec3(uv * detail_scale + vec2(0.29, 0.66), float(section)),
			dx * detail_scale, dy * detail_scale);
	float fringe = smoothstep(0.04, 0.42, artwork.a) * (1.0 - smoothstep(0.62, 0.99, artwork.a));
	artwork.a = clamp(artwork.a + (detail.a - 0.56) * strength * fringe, 0.0, 1.0);
	artwork.rgb *= 1.0 + (detail.g - 0.28) * (strength * 1.32);
	return artwork;
}

vec4 rain_cloud_sample(int slot, int section, vec4 track, vec2 uv, vec2 dx, vec2 dy,
		float geometry_alpha, float alpha_curve, float flash) {
	if (slot == 28) {
		return vec4(rain_airlight * track.a, track.a) * (geometry_alpha * 0.45);
	}
	bool ceiling = slot == 27;
	bool cap = slot == 11;
	float storm_art = thunder_art_share(section);
	float mip_scale = mix(ceiling ? 0.95 : 1.10, ceiling ? 1.22 : 1.48, storm_art);
	int atlas_slice = section == THUNDER_SCUD_SHEET ? WET_SCUD_SHEET : section;
	vec4 art = textureGrad(cloud_layer_art, vec3(uv, float(atlas_slice)), dx * mip_scale, dy * mip_scale);
	if (storm_art == 0.0 && (ceiling || cap || (slot >= 8 && slot <= 10))) {
		art = wet_cloud_relief(section, art, uv, dx, dy, ceiling ? 0.37 : 0.24);
	}
	float density = pow(clamp(art.a, 0.0, 1.0), alpha_curve);
	bool low_cloud = slot >= 12 && slot <= 26;
	float coverage = density * geometry_alpha;
	vec3 day_tint = mix(vec3(1.02, 1.07, 0.87), vec3(1.0), night_amount);
	float lighting = ceiling ? 1.38 : (cap ? 0.71 : 1.62);
	vec3 cloud = art.rgb * track.rgb * lighting * day_tint;
	// Diffuse light in the saturated storm air supplies a broad underlying
	// signal. Keep baked shadow relief separate from the texture's opacity.
	float scatter = ceiling ? 0.54 : (low_cloud || cap ? 0.55 : 1.17);
	float day_light = rain_day_light();
	float thunder_share = thunder_cloud_share();
	if (slot >= 8 && slot <= 10) {
		// The rear sheet lets more diffuse light through its lit fringes.
		// Reading this from RGB preserves the independently authored opacity.
		float translucence = smoothstep(0.23, 0.54, art.g);
		float dense_share = mix(0.34, 0.70, thunder_share);
		scatter *= 1.0 - day_light * dense_share * (1.0 - translucence);
	}
	cloud += rain_airlight * track.a * scatter;
	// The low thunder ceiling absorbs more daylight than the sheet behind it.
	// Preserve the brighter openings through the upper sheet and thin edges.
	float thunder_gain = ceiling ? 0.59 : (low_cloud ? 0.65 : 0.79);
	cloud *= mix(1.0, mix(0.81, thunder_gain, thunder_share), day_light);
	cloud = mix(cloud, rain_airlight * track.a * (0.74 + 0.40 * art.g),
			night_amount * (ceiling ? 0.80 : 0.76));
	cloud += lightning_tint * flash * track.a * (0.62 + (1.0 - density) * 0.12);
	return vec4(cloud, track.a) * coverage;
}

// Snow and blizzard share their projection and retain different optical profiles.
vec4 winter_cloud_sample(int slot, int section, vec4 track, vec2 uv, vec2 uv_dx, vec2 uv_dy,
		vec2 profile, float altitude, float footprint, float alpha_curve, float alignment, float flash) {
	float distance_haze = exp(-max(altitude, 0.0) * 5.4);
	vec3 fog = winter_record_optics ? winter_air_fog : sky_horizon_fog;
	vec3 lower = winter_record_optics ? winter_air_lower : sky_lower_color;
	vec3 air = mix(lower, fog, 0.44);
	if (slot == 28) {
		return vec4(air * track.a, track.a) * (0.24 * footprint);
	}
	bool ceiling = slot == 27;
	bool horizon = slot >= 12 && slot <= 26;
	vec4 art = textureGrad(cloud_layer_art, vec3(uv, float(section)), uv_dx, uv_dy);
	if (ceiling || slot == 11) {
		art = wet_cloud_relief(section, art, uv, uv_dx, uv_dy, dot(profile, vec2(0.30, 0.40)));
	}
	float density = pow(clamp(art.a, 0.0, 1.0), alpha_curve);
	float opacity = density * footprint;
	if (horizon) {
		opacity *= dot(profile, vec2(0.19, 0.11)) * distance_haze;
	}
	vec3 albedo = art.rgb;
	// The texture has baked shadow structure. The record tint multiplies it
	// in linear light before a diffuse weather-colored scattering contribution.
	float optic_gain = dot(profile, vec2(1.78, 1.90));
	float air_gain = dot(profile, vec2(0.34, 0.29));
	vec3 radiance = albedo * track.rgb * optic_gain + air * (air_gain * track.a);
	vec3 incident = winter_record_optics ? winter_air_sun : sun_cloud_light;
	radiance += incident * track.a * alignment * 0.042;
	if (ceiling) {
		// Thin, low-angle regions show brighter diffuse sky through the deck.
		// Their breakup follows the density image instead of a horizon ring.
		float thin = 1.0 - smoothstep(0.13, 0.88, density);
		float below_deck = exp(-max(altitude, 0.0) * 1.9);
		float leak = below_deck * thin * dot(profile, vec2(0.21, 0.29));
		radiance = mix(radiance, air * (0.91 * track.a), leak);
	}
	if (horizon) {
		radiance = mix(radiance, air * track.a, 0.54);
	}
	if (ceiling) {
		// Ordinary snow's thinner, darker deck reveals detail at midday.
		float snow_contrast = (art.g - 0.30) * 0.40 * track.a;
		vec3 soft_snow = max(vec3(0.0), radiance * 0.64 + vec3(snow_contrast));
		radiance = mix(radiance, soft_snow, profile.x * (1.0 - 0.45 * night_amount));
		// Blowing snow brightens the air below the main deck. Use the
		// calibrated scene fog color so the far terrain joins the same air.
		float below_snow = 1.0 - smoothstep(0.025, 0.37, altitude);
		radiance = mix(radiance, fog * track.a * 1.34,
				profile.y * below_snow * (1.0 - night_amount) * 0.74);
		radiance += vec3((art.g - 0.33) * 0.09 * track.a) * profile.y * (1.0 - night_amount);
	}
	float neutrality = dot(profile, vec2(0.18, 0.32));
	float luminance = dot(radiance, vec3(0.2126, 0.7152, 0.0722));
	radiance = mix(radiance, vec3(luminance), neutrality);
	radiance += lightning_tint * flash * track.a * (0.62 + (1.0 - density) * 0.12);
	return vec4(radiance, track.a) * opacity;
}


float clear_sector(float azimuth, float bearing, float width) {
	float offset = abs(mod(azimuth - radians(bearing) + PI, TAU) - PI);
	return 1.0 - smoothstep(radians(width * 0.48), radians(width), offset);
}


float clear_cloud_footprint(int slot, float elevation, float azimuth) {
	float angle = degrees(elevation);
	if (slot == 0) {
		// The high shallow cap reaches farther down toward the east.
		float eastern_shoulder = clear_sector(azimuth, 80.0, 43.0) * smoothstep(23.0, 56.0, angle);
		return max(eastern_shoulder, smoothstep(43.0, 69.0, angle));
	}
	if (slot == 1) {
		return clear_sector(azimuth, 96.0, 32.0) * smoothstep(8.0, 15.0, angle)
				* (1.0 - smoothstep(18.0, 25.0, angle));
	}
	if (slot == 2) {
		float bearing = mix(270.0, 296.0, smoothstep(28.0, 47.0, angle));
		return clear_sector(azimuth, bearing, 31.0) * smoothstep(18.0, 30.0, angle)
				* (1.0 - smoothstep(44.0, 61.0, angle));
	}
	if (slot == 3) {
		// Three lower arcs feed a high cap. Leaving air between them keeps
		// the same cirrus tile from forming a continuous fan toward the pole.
		float north = clear_sector(azimuth, 11.0, 62.0) * smoothstep(8.0, 17.0, angle)
				* (1.0 - smoothstep(31.0, 42.0, angle));
		float southeast = clear_sector(azimuth, 148.0, 42.0) * smoothstep(4.0, 13.0, angle)
				* (1.0 - smoothstep(19.0, 29.0, angle));
		float southwest = clear_sector(azimuth, 207.0, 45.0) * smoothstep(13.0, 28.0, angle)
				* (1.0 - smoothstep(53.0, 70.0, angle));
		return max(max(north, southeast), max(southwest, smoothstep(63.0, 76.0, angle)));
	}
	if (slot == 6) {
		// Broken clouds occupy three low sectors. The high shell opens above
		// the low, unobstructed west and reconnects close to the pole.
		float northeast = clear_sector(azimuth, 34.0, 39.0) * smoothstep(15.0, 28.0, angle)
				* (1.0 - smoothstep(46.0, 56.0, angle));
		float southeast = clear_sector(azimuth, 135.0, 42.0) * smoothstep(10.0, 19.0, angle)
				* (1.0 - smoothstep(35.0, 46.0, angle));
		float south = clear_sector(azimuth, 203.0, 31.0) * smoothstep(3.0, 12.0, angle)
				* (1.0 - smoothstep(16.0, 34.0, angle));
		float high_cap = smoothstep(51.0, 73.0, angle) * (1.0 - clear_sector(azimuth, 270.0, 62.0));
		float pole = smoothstep(72.0, 86.0, angle);
		return max(max(northeast, southeast), max(south, max(high_cap, pole)));
	}
	return 1.0;
}


vec4 wet_cloud_layer(vec4 coverage, vec3 gain, vec3 scatter) {
	float opacity = clamp(coverage.a, 0.0, 1.0);
	vec3 light = coverage.rgb / max(coverage.a, 1.0) * gain + scatter * opacity;
	return vec4(light, 1.0 - opacity);
}

float record_belt_coverage(int slot, vec4 band, float elevation, float azimuth) {
	// The main aprons spread toward the sides as they rise. The separate
	// east and west pieces taper in the other direction. Values describe
	// smooth angular profiles fitted to the vertex-alpha coverage.
	const vec4 elevations[4] = vec4[](vec4(-2.4, 15.3, 29.7, 45.4), vec4(-1.2, 12.4, 22.3, 49.4),
			vec4(-3.0, 11.9, 17.2, 44.7), vec4(-2.6, 9.2, 14.0, 45.5));
	const vec3 sectors[4] = vec3[](vec3(50.0, 110.0, 0.45), vec3(100.5, 20.2, 0.36),
			vec3(50.0, 107.5, 0.36), vec3(86.2, 30.6, 0.20));
	bool lower = slot >= 12;
	bool side = slot != 8 && slot != 12;
	int profile = (lower ? 2 : 0) + (side ? 1 : 0);
	vec4 height = elevations[profile];
	vec3 sector = sectors[profile];
	float angle = degrees(elevation);
	float span = lower ? 35.0 : 43.0;
	float width = mix(sector.x, sector.y, clamp(angle / span, 0.0, 1.0));
	float distance = side ? abs(mod(azimuth - band.z + PI, TAU) - PI) : acos(clamp(abs(cos(azimuth)), 0.0, 1.0));
	float coverage = smoothstep(height.x, height.y, angle) * (1.0 - smoothstep(height.z, height.w, angle));
	float horizon_edge = smoothstep(0.0, 2.0, angle);
	return coverage * horizon_edge * (1.0 - smoothstep(width * sector.z, width, degrees(distance)));
}

float record_cloud_coverage(int slot, vec4 band, float elevation, float azimuth) {
	float angle = degrees(elevation);
	float envelope = cloud_slot_envelope(slot, band, elevation, azimuth, band.y);
	if (slot < 8) {
		// Match the integrated vertex-alpha coverage of the irregular high cloud
		// patches. Angular bounds alone cover several times their solid angle.
		const float alpha_gain[8] = float[](0.112, 0.103, 0.143, 0.229, 0.253, 0.137, 0.235, 0.329);
		return envelope * alpha_gain[slot];
	}
	if (slot == 27) {
		// The shallow lower cloud dome has a transparent rim near the horizon.
		return smoothstep(0.0, 20.0, angle);
	}
	if (slot == 11) {
		return smoothstep(20.0, 35.0, angle);
	}
	if (slot == 28) {
		// The fill mesh carries full alpha below the atmospheric rim. Its upper
		// band then blends roughly linearly with elevation, including at zero.
		return clamp((2.9 - angle) / 3.8, 0.0, 1.0);
	}
	if (slot >= 8 && slot <= 14) {
		return record_belt_coverage(slot, band, elevation, azimuth);
	}
	if (slot >= 15 && slot <= 26) {
		// The low bank strips have smaller solid-angle coverage than their
		// bounding wedges. Keep their opacity separate from the fill layer.
		const float bank_gain[12] = float[](0.666, 0.708, 0.728, 0.656, 0.651, 0.595,
				0.652, 0.645, 0.834, 0.632, 0.561, 0.607);
		return envelope * bank_gain[slot - 15];
	}
	return envelope;
}

vec2 cloud_mesh_uv(vec2 coordinates, vec4 band, bool belt, float feature_scale) {
	bool wrapped = belt && band.w >= PI - 0.001;
	vec2 zoom = vec2(wrapped ? 1.0 : 1.0 / feature_scale, 1.0 / feature_scale);
	return (coordinates - 0.5) * zoom + 0.5;
}

vec2 cloud_mesh_gradient(vec2 gradient, bool belt) {
	if (belt) {
		// Whole belts repeat an integral number of times across the seam.
		gradient.x -= round(gradient.x);
	}
	return gradient;
}

vec4 record_cloud_layers(vec3 ray, vec3 air) {
	float altitude = max(0.0, ray.y);
	float elevation = asin(clamp(ray.y, -1.0, 1.0));
	float horizontal = length(ray.xz);
	vec2 bearing = horizontal > 0.0001 ? ray.xz / horizontal : vec2(0.0, -1.0);
	float azimuth = atan(bearing.x, -bearing.y);
	vec2 tangent = vec2(-bearing.y, bearing.x);
	vec2 longitude_gradient = vec2(dot(tangent, dFdx(bearing)), dot(tangent, dFdy(bearing))) / TAU;
	vec2 elevation_gradient = vec2(dFdx(elevation), dFdy(elevation));
	float feature_scale = clamp(cloud_feature_size, 0.35, 3.0);
	// Intersect the view with distinct flattened domes before projecting into
	// the plane of their artwork. The low shell compresses toward the zenith.
	vec2 upper_dome = ray.xz / length(vec3(ray.xz, altitude * 2.37)) / feature_scale;
	vec2 lower_dome = ray.xz / length(vec3(ray.xz, altitude * 3.94)) / feature_scale;
	vec2 dome_dx = dFdx(upper_dome);
	vec2 dome_dy = dFdy(upper_dome);
	vec2 lower_dx = dFdx(lower_dome);
	vec2 lower_dy = dFdy(lower_dome);
	vec4 clouds = vec4(air, 1.0);
	vec2 mesh_lookup = sky_mesh_lookup_coordinates(azimuth, elevation);
	float wet_coverage = clamp(dot(wet_cloud_profiles, vec4(1.0)), 0.0, 1.0);
	float flash = cloud_lightning_flash(ray, wet_coverage);
	float alpha_curve = exp2(-1.4 * cloud_cover_bias);
	for (int active_slot = 0; active_slot < min(cloud_active_slots, 29); active_slot++) {
		int slot = cloud_slot_ids[active_slot];
		if (cloud_layer_isolate >= 0 && cloud_layer_isolate != slot) {
			continue;
		}
		vec4 band = cloud_slot_bands[slot];
		vec4 layout = cloud_slot_uv_layout[slot];
		bool belt = layout.z > 0.5 && slot < 27;
		vec4 mesh = cloud_mesh_enabled ? sky_mesh_sample(cloud_mesh_directions, mesh_lookup, slot) : vec4(0.0);
		vec2 mesh_uv = cloud_mesh_uv(mesh.xy, band, belt, feature_scale);
		vec2 mesh_dx = cloud_mesh_gradient(dFdx(mesh_uv), belt);
		vec2 mesh_dy = cloud_mesh_gradient(dFdy(mesh_uv), belt);
		float visibility = cloud_mesh_enabled ? mesh.a : record_cloud_coverage(slot, band, elevation, azimuth);
		if (visibility <= 0.0001) {
			continue;
		}
		vec4 params = cloud_slot_parameters[active_slot];
		vec2 uv = vec2(0.5) + upper_dome * layout.xy;
		vec2 dx = dome_dx * layout.xy;
		vec2 dy = dome_dy * layout.xy;
		if (cloud_mesh_enabled) {
			uv = mesh_uv;
			dx = mesh_dx;
			dy = mesh_dy;
			if (slot >= 15 && slot <= 26) {
				uv.y = clamp(uv.y + params.y, 0.002, 0.998) - params.y;
			}
		} else if (slot == 11) {
			const mat2 cap_uv = mat2(vec2(-0.265, -1.01), vec2(1.01, -0.265));
			uv = vec2(0.58, 0.25) + cap_uv * upper_dome;
			dx = cap_uv * dome_dx;
			dy = cap_uv * dome_dy;
		} else if (slot == 27) {
			uv = vec2(0.5) + lower_dome * 0.962;
			dx = lower_dx * 0.962;
			dy = lower_dy * 0.962;
		} else if (layout.z > 0.5) {
			bool apron = slot >= 8 && slot <= 10;
			bool lower_belt = slot >= 12 && slot <= 14;
			float repeats = apron ? 6.0 : layout.x;
			float span = max(band.y - band.x, radians(0.5));
			float v_slope = -layout.y / span;
			float v = 1.0 + (elevation - band.x) * v_slope;
			if (apron || lower_belt) {
				// The apron wraps evenly in longitude. Perspective through the
				// tilted belt bends its elevation-to-texture relationship.
				vec3 curve = apron ? vec3(0.984, -1.45, 0.13) : vec3(0.998, -1.38, -0.49);
				v = curve.x + elevation * (curve.y + elevation * curve.z);
				v_slope = curve.y + 2.0 * elevation * curve.z;
			}
			uv = vec2(-azimuth / TAU * repeats, v);
			if (slot >= 15 && slot <= 26) {
				// Horizon rows are separate atlas images, so their borders share no texels.
				uv.y = clamp(uv.y + params.y, 0.002, 0.998) - params.y;
			}
			dx = vec2(-longitude_gradient.x * repeats, elevation_gradient.x * v_slope);
			dy = vec2(-longitude_gradient.y * repeats, elevation_gradient.y * v_slope);
		}
		uv += params.xy;
		int first = int(params.z);
		int last = min(first + int(params.w), 80);
		vec4 artwork_sum = vec4(0.0);
		float total_weight = 0.0;
		for (int item = first; item < last; item++) {
			float weight = cloud_art_tracks[item].x;
			vec4 artwork = vec4(1.0);
			if (slot != 28) {
				int section = cloud_art_slices[item];
				if (section >= MISSING_SOURCE_TEXTURE) {
					artwork = constant_cloud_texel(section);
				} else if (section == WORLDSPACE_VEIL || section == WORLDSPACE_VEIL_TRIM) {
					artwork = worldspace_veil(section, uv, dx, dy);
				} else {
					artwork = textureGrad(cloud_record_art, vec3(uv, float(section)), dx, dy);
				}
			}
			artwork_sum += weight * artwork;
			total_weight += weight;
		}
		vec4 tint = cloud_record_colors[active_slot] / max(total_weight, 0.0001);
		vec4 artwork = artwork_sum / max(total_weight, 0.0001);
		float coverage = pow(clamp(artwork.a, 0.0, 1.0), alpha_curve);
		float opacity = clamp(coverage * total_weight * tint.a * visibility, 0.0, 1.0);
		vec3 color = tint.rgb * artwork.rgb + vec3(record_sky_scale) + lightning_tint * flash;
		clouds = over(cloud_layer(color, opacity), clouds);
	}
	return clouds;
}

vec4 layered_clouds(vec3 ray, vec3 dry_air) {
	if (source_weather_grade) {
		return record_cloud_layers(ray, dry_air);
	}
	float altitude = ray.y;
	float elevation = asin(clamp(altitude, -1.0, 1.0));
	float horizontal = length(ray.xz);
	vec2 bearing = horizontal > 0.0001 ? ray.xz / horizontal : vec2(0.0, -1.0);
	float azimuth = atan(bearing.x, -bearing.y);
	vec2 tangent = vec2(-bearing.y, bearing.x);
	float inv_tau = 1.0 / TAU;
	vec2 longitude_gradient = vec2(dot(tangent, dFdx(bearing)), dot(tangent, dFdy(bearing))) * inv_tau;
	vec2 elevation_gradient = vec2(dFdx(elevation), dFdy(elevation));
	float feature_scale = clamp(cloud_feature_size, 0.35, 3.0);
	vec2 dome = ray.xz / max(0.94, 1.0 + altitude) / feature_scale;
	vec2 dome_dx = dFdx(dome);
	vec2 dome_dy = dFdy(dome);
	// The far skirt and low ceiling use independent continuous projections.
	// Neither stretches the edges of an azimuth strip from horizon to zenith.
	const mat2 apron_rotation = mat2(vec2(0.921, 0.391), vec2(-0.391, 0.921));
	vec2 apron_dome = apron_rotation * dome;
	vec2 apron_uv = apron_dome * vec2(1.71, 1.83) + vec2(0.39, 0.31) - rain_apron_offset;
	vec2 apron_dx = dFdx(apron_uv);
	vec2 apron_dy = dFdy(apron_uv);
	// Integer repeats and bearing derivatives keep the apron continuous at the
	// longitude wrap. Cap and ceiling use separate shell heights and offsets.
	const float storm_apron_repeats = 6.0;
	float storm_apron_height = 1.37 / feature_scale;
	vec2 storm_apron_uv = vec2(azimuth * inv_tau * storm_apron_repeats, -elevation * storm_apron_height)
			+ vec2(0.50, 0.983) - rain_apron_offset;
	vec2 storm_apron_dx = vec2(longitude_gradient.x * storm_apron_repeats, -elevation_gradient.x * storm_apron_height);
	vec2 storm_apron_dy = vec2(longitude_gradient.y * storm_apron_repeats, -elevation_gradient.y * storm_apron_height);
	const mat2 storm_rotation = mat2(vec2(0.959, -0.284), vec2(0.284, 0.959));
	vec2 storm_ceiling_uv = storm_rotation * storm_shell_map(ray, 0.20, 1.089) / feature_scale;
	vec2 storm_ceiling_dx = dFdx(storm_ceiling_uv);
	vec2 storm_ceiling_dy = dFdy(storm_ceiling_uv);
	vec2 storm_cap_uv = storm_shell_map(ray, 0.40, 0.84) / feature_scale;
	vec2 storm_cap_dx = dFdx(storm_cap_uv);
	vec2 storm_cap_dy = dFdy(storm_cap_uv);
	float light_alignment = max(dot(ray, normalize(cloud_key_direction)), 0.0);
	vec2 light_shift = cloud_key_direction.xz - dome * max(cloud_key_direction.y, 0.10);
	light_shift *= 0.024 / max(length(light_shift), 0.20);
	float optical_relief = atmospheric_depth * mix(1.0, 0.33, night_amount);
	float alpha_curve = exp2(-1.4 * cloud_cover_bias);
	float wet_weight = clamp(dot(wet_cloud_profiles, vec4(1.0)), 0.0, 1.0);
	float flash = cloud_lightning_flash(ray, wet_weight);
	float dry_weight = 1.0 - wet_weight;
	float rain_weight = dot(wet_cloud_profiles.xy, vec2(1.0));
	float winter_weight = dot(wet_cloud_profiles.zw, vec2(1.0));
	vec2 winter_profile = wet_cloud_profiles.zw / max(winter_weight, 0.0001);
	vec3 winter_backdrop = winter_sky_background(ray, winter_profile);
	vec3 rain_backdrop = rain_sky_background(ray);
	// A separate diffuse sky behind the storm keeps broad translucent banks
	// readable without clipping the brightest thin spots in the ceiling.
	vec3 storm_backdrop = min(rain_backdrop, mix(horizon_color, sky_lower_color, 0.46));
	rain_backdrop = mix(rain_backdrop, storm_backdrop, thunder_cloud_share() * 0.77);
	float canopy_shade = smoothstep(0.39, 0.66, altitude) * (1.0 - night_amount);
	float rain_gain = 1.0 - 0.26 * canopy_shade * thunder_cloud_share();
	float winter_softness = 0.42 * winter_profile.x * (1.0 - 0.5 * night_amount);
	vec3 winter_tint = mix(vec3(1.0), vec3(0.95, 1.0, 1.045), winter_profile.y * (1.0 - night_amount));
	vec3 winter_gain = mix(vec3(1.0), vec3(0.51, 0.57, 0.62),
			winter_profile.x * (1.0 - 0.82 * night_amount)) * (1.0 - winter_softness) * winter_tint;
	vec3 winter_scatter = winter_backdrop * winter_softness * winter_tint;
	vec2 wet_plane = wet_cloud_plane(ray, feature_scale);
	vec2 wet_dx = dFdx(wet_plane);
	vec2 wet_dy = dFdy(wet_plane);
	vec4 dry_clouds = vec4(0.0, 0.0, 0.0, 1.0);
	vec4 rain_upper = dry_clouds;
	vec4 rain_banks = dry_clouds;
	vec4 winter_upper = dry_clouds;
	vec4 winter_banks = dry_clouds;
	vec4 rain_ceiling = vec4(0.0);
	vec4 rain_apron = vec4(0.0);
	vec4 winter_ceiling = vec4(0.0);
	vec4 winter_apron = vec4(0.0);
	vec4 isolated_rain = vec4(0.0);
	vec4 isolated_winter = vec4(0.0);
	vec2 mesh_lookup = sky_mesh_lookup_coordinates(azimuth, elevation);
	for (int active_slot = 0; active_slot < min(cloud_active_slots, 29); active_slot++) {
		int slot = cloud_slot_ids[active_slot];
		if (cloud_layer_isolate >= 0 && cloud_layer_isolate != slot) {
			continue;
		}
		vec4 parameters = cloud_slot_parameters[active_slot];
		vec4 band = cloud_slot_bands[slot];
		vec4 layout = cloud_slot_uv_layout[slot];
		bool strip = slot >= 12 && slot < 27;
		bool apron = slot >= 8 && slot <= 10;
		bool belt = layout.z > 0.5 && slot < 27;
		float height = strip ? band.y * pow(feature_scale, 0.30) : band.y;
		vec4 mesh = cloud_mesh_enabled ? sky_mesh_sample(cloud_mesh_directions, mesh_lookup, slot) : vec4(0.0);
		vec2 mesh_uv = cloud_mesh_uv(mesh.xy, band, belt, feature_scale);
		vec2 mesh_dx = cloud_mesh_gradient(dFdx(mesh_uv), belt);
		vec2 mesh_dy = cloud_mesh_gradient(dFdy(mesh_uv), belt);
		float envelope = cloud_mesh_enabled ? mesh.a : cloud_slot_envelope(slot, band, elevation, azimuth, height);
		float apron_part = apron ? apron_piece_weight(slot, bearing) : 1.0;
		float wet_mask = wet_weight > 0.0001 && apron_part > 0.0
				? (cloud_mesh_enabled ? envelope : wet_deck_mask(slot, elevation, envelope)) : 0.0;
		float storm_mask = apron_part > 0.0 && wet_cloud_profiles.y > 0.0001
				? (cloud_mesh_enabled ? wet_mask : storm_cloud_footprint(slot, elevation, wet_mask)) : 0.0;
		if ((envelope <= 0.0005 || dry_weight <= 0.0001) && max(wet_mask, storm_mask) <= 0.0001) {
			continue;
		}
		float geometry_alpha = cloud_mesh_enabled ? envelope : envelope * cloud_slot_gain(slot);
		float slot_phase = float(slot);
		vec2 phase = fract(vec2(0.618034, 0.414214) * slot_phase + vec2(0.27, 0.11));
		vec2 uv;
		vec2 uv_dx;
		vec2 uv_dy;
		if (cloud_mesh_enabled) {
			uv = mesh_uv - parameters.xy;
			if (slot >= 15 && slot <= 26) {
				uv.y = clamp(uv.y, 0.003, 0.997);
			}
			uv_dx = mesh_dx;
			uv_dy = mesh_dy;
		} else if (layout.z > 0.5) {
			// A full belt has integral repeats at its seam. Local panels can scale
			// horizontally because their sides have already faded out.
			bool panel = band.w < PI - 0.001;
			float u_repeat = layout.x / (panel ? feature_scale : 1.0);
			float longitude = panel ? mod(azimuth - band.z + PI, TAU) - PI : azimuth;
			float span = max(height - band.x, radians(0.5));
			float v_repeat = layout.y / (strip ? 1.0 : feature_scale);
			float v_gradient = -v_repeat / span;
			float raw_v = (1.0 - (elevation - band.x) / span) * v_repeat - parameters.y;
			float height_uv = strip ? clamp(raw_v, 0.004, 0.996) : raw_v + phase.y;
			if (strip && (raw_v < 0.004 || raw_v > 0.996)) {
				v_gradient = 0.0;
			}
			uv = vec2(longitude * inv_tau * u_repeat + phase.x - parameters.x, height_uv);
			uv_dx = vec2(u_repeat * longitude_gradient.x, v_gradient * elevation_gradient.x);
			uv_dy = vec2(u_repeat * longitude_gradient.y, v_gradient * elevation_gradient.y);
		} else {
			uv = dome * layout.xy + phase - parameters.xy;
			uv_dx = dome_dx * layout.xy;
			uv_dy = dome_dy * layout.xy;
		}

		vec2 dry_uv = uv;
		vec2 dry_uv_dx = uv_dx;
		vec2 dry_uv_dy = uv_dy;
		float sector_offset = mod(azimuth - band.z + PI, TAU) - PI;
		float dry_geometry_alpha = geometry_alpha;
		if (!cloud_mesh_enabled) {
			dry_geometry_alpha *= dry_upper_footprint(slot, elevation, azimuth, sector_offset);
		}
		if (!cloud_mesh_enabled && (slot == 4 || slot == 5 || slot == 7)) {
			// The side panels advance in both texture axes as the bearing changes.
			// A steeper U rate and slight V shear break the regular latitude bands.
			float u_rate = slot == 5 ? 0.86 : 0.98;
			float u_pitch = slot == 7 ? -0.18 : 0.12;
			float v_shear = slot == 7 ? 0.10 : (slot == 5 ? 0.29 : -0.21);
			float local_elevation = elevation - radians(20.0);
			dry_uv.x = (-u_rate * sector_offset + u_pitch * local_elevation) / feature_scale + phase.x - parameters.x;
			dry_uv.y += v_shear * sector_offset;
			dry_uv_dx.x = (-u_rate * longitude_gradient.x * TAU + u_pitch * elevation_gradient.x) / feature_scale;
			dry_uv_dy.x = (-u_rate * longitude_gradient.y * TAU + u_pitch * elevation_gradient.y) / feature_scale;
			dry_uv_dx.y += v_shear * longitude_gradient.x * TAU;
			dry_uv_dy.y += v_shear * longitude_gradient.y * TAU;
		}

		int first = int(parameters.z);
		int last = min(first + int(parameters.w), 80);
		vec3 radiance = vec3(0.0);
		float opacity = 0.0;
		vec4 winter_sample = vec4(0.0);
		vec4 rain_sample = vec4(0.0);
		for (int item = first; item < last; item++) {
			vec4 track = cloud_art_tracks[item];
			if (track.a <= 0.0001) {
				continue;
			}
			int section = cloud_art_slices[item];
			if (section <= -RAIN_SLICE_OFFSET - 1 && rain_weight > 0.0001) {
				int rain_section = -section - 1 - RAIN_SLICE_OFFSET;
				float storm_art = thunder_art_share(rain_section);
				float rain_mask = mix(wet_mask, storm_mask, storm_art);
				if (rain_mask <= 0.0001) {
					continue;
				}
				vec2 rain_uv = uv;
				vec2 rain_dx = uv_dx;
				vec2 rain_dy = uv_dy;
				if (cloud_mesh_enabled) {
					rain_uv += rain_apron_offset;
				} else if (apron) {
					// Adjacent pieces tint the same underlying bank without seams.
					rain_uv = mix(apron_uv, storm_apron_uv, storm_art);
					rain_dx = mix(apron_dx, storm_apron_dx, storm_art);
					rain_dy = mix(apron_dy, storm_apron_dy, storm_art);
				} else if (slot == 27) {
					const vec2 rain_repeat = vec2(1.03, 1.19);
					rain_uv = mix(dome * rain_repeat, storm_ceiling_uv, storm_art) + phase - parameters.xy;
					rain_dx = mix(dome_dx * rain_repeat, storm_ceiling_dx, storm_art);
					rain_dy = mix(dome_dy * rain_repeat, storm_ceiling_dy, storm_art);
				} else if (slot == 11 && storm_art > 0.0) {
					rain_uv = storm_cap_uv + phase - parameters.xy;
					rain_dx = storm_cap_dx;
					rain_dy = storm_cap_dy;
				}
				rain_sample += rain_cloud_sample(slot, rain_section,
						track / rain_weight, rain_uv, rain_dx, rain_dy, rain_mask, alpha_curve, flash);
				continue;
			}
			if (section < 0 && section > -RAIN_SLICE_OFFSET - 1 && winter_weight > 0.0001) {
				if (wet_mask <= 0.0005) {
					continue;
				}
				int winter_section = -section - 1;
				vec2 winter_uv = uv;
				vec2 winter_dx = uv_dx;
				vec2 winter_dy = uv_dy;
				if (cloud_mesh_enabled) {
					winter_uv += rain_apron_offset;
				} else if (apron) {
					winter_uv = apron_uv;
					winter_dx = apron_dx;
					winter_dy = apron_dy;
				} else if (slot == 27) {
					float tilt = 0.42;
					mat2 rotate = mat2(vec2(cos(tilt), sin(tilt)), vec2(-sin(tilt), cos(tilt)));
					float scale = winter_section == WET_SCUD_SHEET ? 0.86 : 0.68;
					vec2 shape = vec2(0.84, 0.97) * scale;
					winter_uv = (rotate * wet_plane) * shape + phase - parameters.xy;
					winter_dx = (rotate * wet_dx) * shape;
					winter_dy = (rotate * wet_dy) * shape;
				}
				winter_sample += winter_cloud_sample(slot, winter_section, track / winter_weight,
						winter_uv, winter_dx, winter_dy, winter_profile, altitude, wet_mask,
						alpha_curve, light_alignment, flash);
				continue;
			}
			if (section < 0 || dry_geometry_alpha <= 0.0005 || dry_weight <= 0.0001) {
				continue;
			}
			track /= dry_weight;
			if (section >= MISSING_SOURCE_TEXTURE) {
				vec4 artwork = constant_cloud_texel(section);
				float coverage = pow(artwork.a, alpha_curve) * dry_geometry_alpha;
				radiance += cloud_art_lighting(artwork.rgb, altitude, light_alignment) * track.rgb * coverage;
				opacity += track.a * coverage;
				continue;
			}
			bool clear_cloud = section >= CLEAR_CLOUD_SLICE_OFFSET;
			if (clear_cloud) {
				section -= CLEAR_CLOUD_SLICE_OFFSET;
			}
			if (slot == 28) {
				float coverage = geometry_alpha * (0.63 + 0.30 * mist);
				radiance += horizon_color * track.rgb * coverage;
				opacity += track.a * coverage;
				continue;
			}
			vec4 artwork = dry_cloud_art(section, dry_uv, dry_uv_dx, dry_uv_dy);
			float density = artwork.a;
			float footprint = dry_geometry_alpha;
			if (clear_cloud && slot <= 7) {
				if (!cloud_mesh_enabled) {
					footprint *= clear_cloud_footprint(slot, elevation, azimuth);
				}
				if (slot == 6 || slot == 7) {
					// Retain the edges while limiting the excess opacity in the densest texels.
					density -= max(0.0, density - 0.23) * 0.46;
				}
			}
			float coverage = pow(clamp(density, 0.0, 1.0), alpha_curve) * footprint;
			vec3 lit = cloud_art_lighting(artwork.rgb, altitude, light_alignment) * track.rgb;
			if (clear_cloud && strip) {
				// Humid air softens the low, distant fair-weather banks into the sky.
				lit = mix(lit, dry_air * track.a, 0.62);
			}
			if (optical_relief > 0.001 && slot <= 7 && section != CIRRUS_SLICE && density > 0.035) {
				// Inspect the same physical cloud along the light's bearing to reveal backlit
				// edges and pockets of shade without altering the artist's coverage mask.
				float toward_light = textureGrad(cloud_layer_art, vec3(dry_uv + light_shift, float(section)), dry_uv_dx, dry_uv_dy).a;
				float thickness_change = artwork.a - toward_light;
				float shade = clamp(-thickness_change * 1.35, 0.0, 0.30);
				float edge_light = clamp(thickness_change * 2.15, 0.0, 0.65);
				lit *= 1.0 - optical_relief * shade;
				lit += sun_cloud_light * track.rgb * (edge_light * optical_relief * (0.48 + 0.62 * light_alignment));
			}
			lit += lightning_tint * vec3(1.32, 1.47, 1.72) * flash * (0.32 + 0.42 * artwork.a) * track.rgb;
			radiance += lit * coverage;
			opacity += track.a * coverage;
		}
		if (cloud_layer_isolate >= 0) {
			isolated_rain = rain_sample * apron_part;
			isolated_winter = winter_sample * apron_part;
		} else if (apron) {
			rain_apron += rain_sample * apron_part;
			winter_apron += winter_sample * apron_part;
		} else if (slot == 27) {
			rain_ceiling = rain_sample;
			winter_ceiling = winter_sample;
		} else if (strip || slot == 28) {
			if (rain_sample.a > 0.0) {
				rain_banks = over(wet_cloud_layer(rain_sample, vec3(rain_gain), vec3(0.0)), rain_banks);
			}
			if (winter_sample.a > 0.0) {
				winter_banks = over(wet_cloud_layer(winter_sample, winter_gain, winter_scatter), winter_banks);
			}
		} else {
			if (rain_sample.a > 0.0) {
				rain_upper = over(wet_cloud_layer(rain_sample, vec3(rain_gain), vec3(0.0)), rain_upper);
			}
			if (winter_sample.a > 0.0) {
				winter_upper = over(wet_cloud_layer(winter_sample, winter_gain, winter_scatter), winter_upper);
			}
		}
		dry_clouds = over(vec4(radiance / max(opacity, 1.0), 1.0 - clamp(opacity, 0.0, 1.0)), dry_clouds);
	}
	float deck_coverage = 1.0 - dry_clouds.a;
	if (cloud_layer_isolate < 0 && optical_relief > 0.001 && dry_weight > 0.004 && deck_coverage > 0.06) {
		// Give the main deck slow, broad density variations underneath the
		// short directional edges. Shade clouds before compositing the air.
		vec3 field = textureLod(cloud_field, vec3(dome * 2.05 - high_wind_offset * 0.36, 0.76), 0.0).rgb;
		float cells = smoothstep(0.28, 0.72, mix(field.r, field.g, 0.28));
		float mass = smoothstep(0.12, 0.86, deck_coverage);
		float underside = mass * mix(0.31, 0.72, cells) * (0.70 + 0.30 * low_cover);
		dry_clouds.rgb *= vec3(1.0) - optical_relief * underside * vec3(1.0, 0.91, 0.76);
		float edge_light = (1.0 - mass) * (1.0 - cells) * pow(light_alignment, 3.5);
		dry_clouds.rgb += sun_cloud_light * (optical_relief * edge_light * deck_coverage * 0.16);
	}
	dry_clouds.rgb += dry_air * dry_clouds.a;
	if (cloud_layer_isolate >= 0) {
		vec4 isolated_rain_layer = wet_cloud_layer(isolated_rain, vec3(rain_gain), vec3(0.0));
		vec4 isolated_winter_layer = wet_cloud_layer(isolated_winter, winter_gain, winter_scatter);
		isolated_rain_layer.rgb += rain_backdrop * isolated_rain_layer.a;
		isolated_winter_layer.rgb += winter_backdrop * isolated_winter_layer.a;
		return dry_clouds * dry_weight + isolated_rain_layer * rain_weight + isolated_winter_layer * winter_weight;
	}
	if (dry_weight > 0.0001) {
		float dry_haze = (0.15 + 0.56 * mist) * exp(-max(altitude, 0.0) * (7.4 - 3.5 * mist));
		dry_clouds = over(cloud_layer(horizon_color, dry_haze), dry_clouds);
	}
	if (wet_weight <= 0.0001) {
		return dry_clouds;
	}

	// Each optical medium resolves its own overlapping shells first. Applying
	// the front's weight to each shell would multiply that fade at every overlap.
	vec4 rain_clouds = vec4(0.0, 0.0, 0.0, 1.0);
	vec4 winter_clouds = rain_clouds;
	float thunder = thunder_cloud_share();
	if (rain_weight > 0.0001) {
		vec4 apron_layer = wet_cloud_layer(rain_apron, vec3(rain_gain), vec3(0.0));
		vec4 ceiling_layer = wet_cloud_layer(rain_ceiling, vec3(rain_gain), vec3(0.0));
		vec4 rain_deck = over(ceiling_layer, apron_layer);
		float banks_in_front = rain_day_light() * mix(0.45, 0.85, thunder);
		rain_deck = mix(over(rain_deck, rain_banks), over(rain_banks, rain_deck), banks_in_front);
		rain_clouds = over(rain_deck, rain_upper);
	}
	if (winter_weight > 0.0001) {
		vec4 apron_layer = wet_cloud_layer(winter_apron, winter_gain, winter_scatter);
		vec4 ceiling_layer = wet_cloud_layer(winter_ceiling, winter_gain, winter_scatter);
		winter_clouds = over(over(over(ceiling_layer, apron_layer), winter_banks), winter_upper);
	}
	float rainy_relief = 1.0 - thunder;
	if ((rain_weight * rainy_relief > 0.004 || winter_weight > 0.004) && atmospheric_depth > 0.001) {
		// Rain and snow may use procedural relief. The storm layers retain the
		// lighting and silhouettes of the independently moving artwork.
		vec3 volume = textureLod(cloud_field, vec3(wet_plane * 1.10 - wind_offset * 0.40, 0.37), 0.0).rgb;
		float thickness = smoothstep(0.22, 0.73, mix(volume.r, volume.g, 0.27));
		float rain_depth = 0.22 * rainy_relief * optical_relief;
		float winter_depth = 0.22 * optical_relief;
		vec3 edge_light = sun_cloud_light * (1.0 - thickness) * 0.20 * light_alignment;
		rain_clouds.rgb = rain_clouds.rgb * (1.0 - rain_depth * thickness) + edge_light * ((1.0 - rain_clouds.a) * rain_depth);
		winter_clouds.rgb = winter_clouds.rgb * (1.0 - winter_depth * thickness) + edge_light * ((1.0 - winter_clouds.a) * winter_depth);
	}
	rain_clouds.rgb += rain_backdrop * rain_clouds.a;
	winter_clouds.rgb += winter_backdrop * winter_clouds.a;
	if (rain_weight > 0.0001) {
		// Keep a diffuse daylight lift while letting projected cloud banks, not
		// an additive strip at a fixed elevation, define the storm silhouette.
		float storm_daylight = storm_deck_daylight * thunder;
		float diffuse_fill = smoothstep(0.00, 0.37, altitude);
		rain_clouds.rgb *= 1.0 + storm_daylight * diffuse_fill * 0.14;
		if (rainy_relief > 0.0001) {
			rain_clouds = over(weather_rain_curtain(ray, bearing, rainy_relief, 0.0, rain_clouds.a), rain_clouds);
		}
	}
	float wet_haze = (0.28 + 0.27 * mist) * exp(-max(altitude, 0.0) * 5.1);
	float distant_rain = smoothstep(0.26, 0.76, storminess) * (1.0 - snowiness)
			* (0.46 - rain_clouds.a * 0.32) * (1.0 - smoothstep(0.005, 0.14, altitude));
	rain_clouds = over(cloud_layer(mix(horizon_color, cloud_shade_color, 0.14), distant_rain), rain_clouds);
	rain_clouds = over(cloud_layer(rain_airlight, wet_haze), rain_clouds);
	winter_clouds = over(cloud_layer(mix(horizon_color, sky_horizon_fog, 0.52), wet_haze), winter_clouds);
	return dry_clouds * dry_weight + rain_clouds * rain_weight + winter_clouds * winter_weight;
}
