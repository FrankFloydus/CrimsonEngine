@tool
extends RefCounted
## Four optical time keys per weather record. Snapshotting all four on a new front
## lets time continue through dawn or midnight even if a transition is interrupted.
const Source := preload("res://world/environment/weather/weather_optics_data.gd")
const Climate := preload("res://world/environment/weather/northern_climate.gd")
const Variants := preload("res://world/environment/weather/regional_variants.gd")
const CHANNELS := {"zenith": "sky_upper", "horizon": "horizon", "fog_near": "fog_near", "fog_far": "fog_far", "key": "sunlight"}
const DECKS := ["cloud_low", "cloud_high", "cloud_bank", "cloud_fill", "cloud_broad", "sky_statics", "effect_lighting"]
const PHASE_GAIN := [0.24, 0.78, 1.0, 0.70]
const AUTHORED_CHANNELS := {
	"graded_zenith": "sky_upper", "graded_lower": "sky_lower", "graded_horizon": "horizon",
	"graded_fog_near": "fog_near", "graded_fog_far": "fog_far", "graded_key": "sunlight", "ambient": "ambient",
	"sun": "sun", "sun_glare": "sun_glare", "moon_glare": "moon_glare", "stars": "stars",
	"lightning_color": "lightning_color",
	"sky_statics": "sky_statics", "cloud_lod_diffuse": "cloud_lod_diffuse", "effect_lighting": "effect_lighting",
}
const AIRLIGHT_CHANNELS := [
	"rain_air_day", "rain_air_night", "rain_far_project", "rain_far_authored",
	"rain_near_project", "rain_near_authored", "blizzard_far_project", "blizzard_far_authored",
	"rain_morning_light",
]
const NO_AIRLIGHT := Color(0.0, 0.0, 0.0, 0.0)
const WINTER_CHANNELS := {
	"horizon": "graded_horizon", "lower": "graded_lower", "zenith": "graded_zenith",
	"key": "graded_key", "far_fog": "graded_fog_far",
}
# Clear uses a stronger, chromatic image-space grade at the sunrise and sunset
# keys. The reference captures between keys calibrate that response through ACES.
# Order: night, first half of dawn, dawn, late dawn, day, dusk, early evening.
const CLEAR_AIR_OFFSETS := {
	"horizon_air_offset": [
		Vector3(0.002, 0.016, 0.020), Vector3(-0.023, 0.143, 0.144),
		Vector3(1.208, 0.125, -0.065), Vector3(0.589, 0.112, -0.106),
		Vector3(-0.291, 0.064, 1.229), Vector3(1.428, 0.052, 0.003), Vector3(0.148, 0.084, 0.105),
	],
	"lower_air_offset": [
		Vector3(0.002, 0.006, 0.021), Vector3(-0.006, 0.094, 0.087),
		Vector3(1.718, 0.285, -0.176), Vector3(0.253, 0.243, -0.014),
		Vector3(-0.111, -0.066, 1.154), Vector3(1.656, 0.125, 0.009), Vector3(0.175, 0.078, 0.098),
	],
	"upper_air_offset": [
		Vector3(0.001, 0.003, 0.008), Vector3(-0.004, 0.001, 0.003),
		Vector3(0.126, 0.066, 0.025), Vector3(0.042, 0.069, 0.003),
		Vector3(-0.028, -0.040, 0.280), Vector3(0.090, 0.039, -0.004), Vector3(0.004, 0.037, 0.048),
	],
}
const AIR_PHASE_INDEX := [0, 2, 4, 5]
const AIR_SHOULDER_INDEX := [1, 3, -1, 6]
const AIR_SHOULDER_FRACTION := [0.50, 0.40, 0.0, 0.30]

var authored_color_strength := 0.65

var _cache := {}
var _outgoing: Dictionary
var _incoming: Dictionary


# Match the scene's ACES daylight response once. Keep the measured differences
# between regions at every key, including regions that share a weather family.
func _grade(raw: Color, base: Color, base_day: Color, art_key: Color, art_day: Color, phase: int) -> Color:
	var graded := Color.BLACK
	for c in 3:
		var gain := clampf((art_day[c] + 0.025) / (base_day[c] + 0.025), 0.35, 3.5)
		var phase_level: float = PHASE_GAIN[phase]
		var mapped := maxf(0.0, art_day[c] + (base[c] - base_day[c]) * gain) * phase_level
		graded[c] = maxf(0.0, lerpf(art_key[c], mapped, 0.38) + (raw[c] - base[c]) * gain * phase_level)
	return graded


func _relative_tint(raw: Color, anchor: Color) -> Color:
	var tint := Color.WHITE
	for c in 3:
		tint[c] = clampf(pow((raw[c] + 0.025) / (anchor[c] + 0.025), 0.42), 0.28, 2.1)
	return tint


func _curves(id: int, kind: StringName) -> Dictionary:
	if _cache.has(id):
		return _cache[id]
	var measurements := Source.optics_for(id)
	var family_region := &"snow_country" if kind == &"snow" or kind == &"blizzard" else &"pine_forest"
	var lighting_only := kind == &"lighting_only"
	var standard := measurements if lighting_only else Source.optics_for(Variants.record_for(family_region, kind, false))
	var blizzard := Source.optics_for(Variants.record_for(&"snow_country", &"blizzard", false))
	var curves := {}
	var clear_weight := float(kind == &"clear")
	curves.clear_scene_weight = [clear_weight, clear_weight, clear_weight, clear_weight]
	# Give Clear its authored daytime key intensity through both blend axes.
	var clear_day_sunlight := float(measurements.sunlight_scale[2]) if kind == &"clear" else 1.0
	curves.clear_day_sunlight_scale = [1.0, 1.0, clear_day_sunlight, 1.0]
	var thunder_weight := float(kind == &"thunderstorm")
	curves.thunder_scene_weight = [thunder_weight, thunder_weight, thunder_weight, thunder_weight]
	for channel: String in CLEAR_AIR_OFFSETS:
		var offsets: Array = []
		for offset: Vector3 in CLEAR_AIR_OFFSETS[channel]:
			offsets.append(offset * clear_weight)
		curves[channel] = offsets
	for channel in measurements:
		var track: Array = measurements[channel].duplicate()
		if track[0] is Color:
			for p in 4:
				track[p] = (track[p] as Color).srgb_to_linear()
		curves[channel] = track
	# Blend the authored values in their original display encoding before converting
	# to Godot's linear lighting space. Keep the project grade separately for comparison.
	for output: String in AUTHORED_CHANNELS:
		curves["authored_" + output] = measurements[AUTHORED_CHANNELS[output]]
	for channel in ["tint_color", "volume_color", "ambient_x_neg", "ambient_x_pos", "ambient_z_neg",
			"ambient_z_pos", "ambient_y_pos", "ambient_y_neg"]:
		curves["record_" + channel] = measurements[channel]
	var art: Dictionary = Climate.PALETTES.get(kind, {})
	for output in CHANNELS:
		var input: String = CHANNELS[output]
		if lighting_only:
			curves["graded_" + output] = curves[input].duplicate()
			continue
		var keys: Array = []
		var base_day: Color = standard[input][2].srgb_to_linear()
		var art_day: Color = art[output][2].srgb_to_linear()
		for p in 4:
			keys.append(_grade(curves[input][p], standard[input][p].srgb_to_linear(), base_day, art[output][p].srgb_to_linear(), art_day, p))
		curves["graded_" + output] = keys
	var lower_sky: Array = []
	for p in 4:
		var upper: Color = curves.graded_zenith[p]
		var horizon: Color = curves.graded_horizon[p]
		# Skyrim defines a distinct low-sky tint between the zenith and the horizon.
		var lower: Color = curves.sky_lower[p]
		var reference_mid: Color = curves.sky_upper[p].lerp(curves.horizon[p], 0.5)
		lower_sky.append(upper.lerp(horizon, 0.58) * _relative_tint(lower, reference_mid))
	curves["graded_lower"] = curves.sky_lower if lighting_only else lower_sky
	_add_airlight_tracks(curves, kind)
	_add_winter_optics(curves, kind)
	for deck: String in DECKS:
		var tint_keys: Array = []
		var anchor: Color = standard[deck][2].srgb_to_linear()
		# The existing deck lighting was calibrated against the midday blizzard.
		# Retain a portion of the measured family-to-family difference at that key.
		var family_tint := Color.WHITE.lerp(_relative_tint(anchor, blizzard[deck][2].srgb_to_linear()), 0.32)
		for p in 4:
			tint_keys.append(_relative_tint(curves[deck][p], anchor) * family_tint)
		curves[deck + "_tint"] = tint_keys
	var distant_bank: Array = []
	for p in 4:
		var lod: Color = curves.cloud_lod_diffuse[p]
		var tint: Color = curves.cloud_bank_tint[p]
		# Black is the unused LOD diffuse slot on these records.
		if lod.get_luminance() > 0.0:
			tint *= Color.WHITE.lerp(_relative_tint(lod, curves.cloud_bank[p]), 0.5)
		distant_bank.append(tint)
	curves["distant_bank_tint"] = distant_bank
	_cache[id] = curves
	return curves


func _add_airlight_tracks(curves: Dictionary, kind: StringName) -> void:
	# Calibrate the Fog deck against the matched morning and midday reference.
	# These gains apply to the sky radiance independently of scene fog and light.
	curves.fog_sky_radiance_gain = [Color.WHITE, Color.WHITE, Color.WHITE, Color.WHITE]
	if kind == &"fog":
		curves.fog_sky_radiance_gain = [
			Color.WHITE, Color(1.34, 1.92, 1.99), Color(0.75, 1.01, 0.97), Color.WHITE,
		]
	for channel: String in AIRLIGHT_CHANNELS:
		curves[channel] = [NO_AIRLIGHT, NO_AIRLIGHT, NO_AIRLIGHT, NO_AIRLIGHT]
	if kind in [&"rain", &"thunderstorm"]:
		var day_scale := 3.45 if kind == &"thunderstorm" else 1.40
		# Diffuse morning light brightens the rain ceiling and the distant air.
		# Store it on the dawn track so it follows the solar phase and the rain's
		# own share of an interrupted front.
		if kind == &"rain":
			curves.rain_morning_light[1] = Color(0.097, 0.094, 0.091, 0.0)
		for phase in 4:
			var fog: Color = curves.fog_far[phase]
			var sunlight: Color = curves.sunlight[phase]
			curves.rain_air_day[phase] = fog * day_scale
			curves.rain_air_night[phase] = (fog * 1.08 + sunlight * 0.22) * Color(0.56, 0.53, 0.55)
			curves.rain_far_project[phase] = curves.graded_fog_far[phase]
			curves.rain_far_authored[phase] = fog
			curves.rain_near_project[phase] = curves.graded_fog_near[phase]
			curves.rain_near_authored[phase] = curves.fog_near[phase]
	elif kind == &"blizzard":
		curves.blizzard_far_project = curves.graded_fog_far
		curves.blizzard_far_authored = curves.fog_far


func _add_winter_optics(curves: Dictionary, kind: StringName) -> void:
	# Keep weighted winter samples in the same snapshot as the main optical tracks.
	# Retargeting a front preserves the light in the winter deck at every hour key.
	var share := float(kind == &"snow" or kind == &"blizzard")
	var sun_strength := float(Climate.PROFILES[kind].sun_strength) * share
	curves.winter_share = [share, share, share, share]
	curves.winter_sun_strength = [sun_strength, sun_strength, sun_strength, sun_strength]
	curves.winter_sky_scale = []
	for phase in 4:
		curves.winter_sky_scale.append(curves.sky_scale[phase] * share)
	for name: String in WINTER_CHANNELS:
		var channel: String = WINTER_CHANNELS[name]
		var project: Array = []
		var authored: Array = []
		for phase in 4:
			project.append(curves[channel][phase] * share)
			authored.append(curves["authored_" + channel][phase] * share)
		curves["winter_" + name] = project
		curves["winter_authored_" + name] = authored


func winter_optics(sampled: Dictionary, daylight: float) -> Dictionary:
	var share: float = sampled.winter_share
	if share <= 0.0001 or share >= 0.9999:
		return {}
	var result := {"sky_scale": sampled.winter_sky_scale / share,
			"sun_strength": sampled.winter_sun_strength / share}
	for name: String in WINTER_CHANNELS:
		var project: Color = sampled["winter_" + name] / share
		var authored: Color = sampled["winter_authored_" + name] / share
		result[name] = project.lerp(authored.srgb_to_linear(), authored_color_strength)
	var blizzard: Color = sampled.blizzard_far_project.lerp(sampled.blizzard_far_authored, authored_color_strength) / share
	result.far_fog += blizzard * (0.88 * daylight)
	return result


func transition_to(id: int, kind: StringName, old_fraction: float) -> void:
	var target := _curves(id, kind)
	if _incoming.is_empty():
		_outgoing = target
	elif old_fraction >= 1.0:
		_outgoing = _incoming
	elif old_fraction > 0.0:
		var snapshot := {}
		for key in _incoming:
			var track: Array = []
			for p in _incoming[key].size():
				track.append(lerp(_outgoing[key][p], _incoming[key][p], old_fraction))
			snapshot[key] = track
		_outgoing = snapshot
	_incoming = target


func sample(a: int, b: int, time_weight: float, weather_weight: float) -> Dictionary:
	var result := {}
	for key in _incoming:
		var track: Array = _incoming[key]
		var air_color: bool = CLEAR_AIR_OFFSETS.has(key)
		var value: Variant = _sample_air_track(track, a, b, time_weight) if air_color else lerp(track[a], track[b], time_weight)
		if weather_weight < 1.0:
			track = _outgoing[key]
			var previous: Variant = _sample_air_track(track, a, b, time_weight) if air_color else lerp(track[a], track[b], time_weight)
			value = lerp(previous, value, weather_weight)
		result[key] = value
	for output: String in AUTHORED_CHANNELS:
		var reference: Color = result["authored_" + output]
		result[output] = (result[output] as Color).lerp(reference.srgb_to_linear(), authored_color_strength)
	return result


func _sample_air_track(track: Array, a: int, b: int, phase_weight: float) -> Vector3:
	var from: Vector3 = track[AIR_PHASE_INDEX[a]]
	var to: Vector3 = track[AIR_PHASE_INDEX[b]]
	var shoulder: int = AIR_SHOULDER_INDEX[a]
	if a == b or shoulder < 0:
		return from.lerp(to, phase_weight)
	var middle: Vector3 = track[shoulder]
	var turn: float = AIR_SHOULDER_FRACTION[a]
	if phase_weight < turn:
		return from.lerp(middle, phase_weight / turn)
	return middle.lerp(to, (phase_weight - turn) / (1.0 - turn))


func scene_fog(sampled: Dictionary, daylight: float, rain_night: float, rain_weight: float) -> Dictionary:
	# These were weighted alongside their own weather record before sampling.
	# Clear air can never receive the gain from an approaching thunder front.
	var rain_far_base: Color = sampled.rain_far_project.lerp(sampled.rain_far_authored, authored_color_strength)
	var rain_near_base: Color = sampled.rain_near_project.lerp(sampled.rain_near_authored, authored_color_strength)
	var calibrated: Color = sampled.rain_air_day.lerp(sampled.rain_air_night, rain_night)
	var rain_air := rain_far_base.lerp(calibrated, smoothstep(0.0, 0.70, authored_color_strength))
	var morning_light: Color = sampled.rain_morning_light
	var blizzard: Color = sampled.blizzard_far_project.lerp(sampled.blizzard_far_authored, authored_color_strength)
	var near_fog: Color = sampled.graded_fog_near + (rain_air - rain_near_base) * 0.55 + morning_light * 0.22
	var far_fog: Color = sampled.graded_fog_far + rain_air - rain_far_base + blizzard * (0.88 * daylight)
	far_fog += morning_light * 0.72
	near_fog.a = 1.0
	far_fog.a = 1.0
	var rain_share := maxf(rain_weight, 0.0001)
	return {"near": near_fog, "far": far_fog, "rain": rain_air / rain_share,
			"rain_sky": (rain_air + morning_light) / rain_share}

