@tool
extends Node

const WIND: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/upland_wind.ogg")
const DRIZZLE_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/drizzle_bed.ogg")
const STORM_RAIN_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/storm_rain_bed.ogg")
const MAGIC_STORM_RAIN_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/magic_storm_rain_bed.ogg")
const LIGHT_SNOW_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/light_snow_bed.ogg")
const HEAVY_SNOW_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/heavy_snow_bed.ogg")
const SOUL_CAIRN_WIND_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/soul_cairn_wind_bed.ogg")
const ASHLANDS_WIND_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/ashlands_wind_bed.ogg")
const ASHSTORM_LIGHT_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/ashstorm_light_bed.ogg")
const FOREST_PINE_WIND_BED: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/forest_pine_wind_bed.ogg")
const NEAR_THUNDER: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/ridge_thunder.ogg")
const FAR_THUNDER: AudioStreamOggVorbis = preload("res://world/environment/weather/audio/valley_thunder.ogg")
const WEATHER_THUNDER_CUES: Array[AudioStreamOggVorbis] = [
	preload("res://world/environment/weather/audio/weather_thunder_distant_03.ogg"),
	preload("res://world/environment/weather/audio/weather_thunder_distant_04.ogg"),
	preload("res://world/environment/weather/audio/weather_thunder_distant_01.ogg"),
	preload("res://world/environment/weather/audio/weather_thunder_distant_02.ogg"),
]
const EXTRA_THUNDER_CUES: Array[AudioStreamOggVorbis] = [
	preload("res://world/environment/weather/audio/weather_thunder_extra_01.ogg"),
	preload("res://world/environment/weather/audio/weather_thunder_extra_02.ogg"),
	preload("res://world/environment/weather/audio/weather_thunder_extra_03.ogg"),
	preload("res://world/environment/weather/audio/weather_thunder_extra_04.ogg"),
]
const RECORDS := preload("res://world/environment/weather/weather_fx_records.gd")
const SOUND_SPEED_MPS := 343.0
const SILENT_GAIN := 0.001
const OPEN_CUTOFF := 19000.0
const SHELTER_CUTOFF := 1100.0
const THUNDER_PAN_DISTANCE := 28.0

# The installed SNDR records supply static attenuation in hundredths of a decibel.
const RAIN_DRIZZLE_DB := -8.37
const RAIN_STORM_DB := -14.10
const SNOW_BED_DB := -14.98
const SOUL_CAIRN_WIND_DB := -7.05
const ASHLANDS_WIND_DB := -7.49
const ASHSTORM_LIGHT_DB := -8.37
const FOREST_PINE_WIND_DB := -15.42
const WORLD_WIND_DB := -14.10
const THUNDER_DB := -3.52
const HELGEN_ATTACK_DB := -13.66
const DISTANT_THUNDER_PITCH_VARIANCE := 0.10
const EXTRA_THUNDER_PITCH_VARIANCE := 0.08
const THUNDER_POLL_MS := 30
const GUST_DB := Vector2(-14.10, -14.54)
const GUST_LENGTHS := [10.1117, 10.9716, 11.5385]

# Weather records that share these type 0 SNAM descriptors.
const LIGHT_SNOW_WEATHERS := [RECORDS.CAMERA_SNOW, 0x000923FD, 0x0010D9EC, 0x0010FEF8]
const SOUL_CAIRN_WIND_WEATHERS := [0x02001407, 0x02014551, 0x02018DBB, 0x02018DBC, 0x02018DBD]
const ASHLANDS_WIND_WEATHERS := [0x04018471, 0x0401D760, 0x04031AC0, 0x04032336, 0x040374B8, 0x040374B9, 0x040374BA]
const ASHSTORM_LIGHT_WEATHERS := [0x0401D760, 0x04032336, 0x040374BA]
const FOREST_PINE_WIND_WEATHERS := [RECORDS.TEST_CLOUDY_RAIN, RECORDS.WORLD_MAP_WEATHER]

class ThunderSlot:
	var stream: AudioStreamOggVorbis
	var voice: AudioStreamPlayer
	var attenuation_db := 0.0
	var pitch_variance := 0.0
	var label: String
	var next_poll_ms := 0
	var busy_until_ms := 0.0


var _wind: AudioStreamPlayer
var _rain: AudioStreamPlayer
var _storm_rain: AudioStreamPlayer
var _magic_storm_rain: AudioStreamPlayer
var _blowing_grass_rain: AudioStreamPlayer
var _snow_bed: AudioStreamPlayer
var _blizzard_bed: AudioStreamPlayer
var _helgen_attack_bed: AudioStreamPlayer
var _soul_cairn_wind: AudioStreamPlayer
var _ashlands_wind: AudioStreamPlayer
var _ashstorm_light: AudioStreamPlayer
var _forest_pine_wind: AudioStreamPlayer
var _volcanic_thunder: AudioStreamPlayer
var _mountain_gusts: Array[AudioStreamPlayer] = []
var _weather_voices: Array[AudioStreamPlayer] = []
var _random := RandomNumberGenerator.new()
var _thunder_random := RandomNumberGenerator.new()
var _last_thunder_cue := -1
var _last_extra_cue := -1
var _thunder_slots: Dictionary[Vector2i, ThunderSlot] = {}
var _thunder_clock_ms := 0.0
var _wind_target := 0.0
var _rain_target := 0.0
var _storm_rain_target := 0.0
var _magic_storm_rain_target := 0.0
var _blowing_grass_rain_target := 0.0
var _snow_bed_target := 0.0
var _blizzard_bed_target := 0.0
var _helgen_attack_target := 0.0
var _soul_cairn_wind_target := 0.0
var _ashlands_wind_target := 0.0
var _ashstorm_light_target := 0.0
var _forest_pine_wind_target := 0.0
var _volcanic_thunder_target := 0.0
var _gust_target := Vector2.ZERO
var _gust_remaining := Vector2.ZERO
var _gust_length := Vector2.ZERO
var _wind_gain := 0.0
var _rain_gain := 0.0
var _storm_rain_gain := 0.0
var _magic_storm_rain_gain := 0.0
var _blowing_grass_rain_gain := 0.0
var _snow_bed_gain := 0.0
var _blizzard_bed_gain := 0.0
var _helgen_attack_gain := 0.0
var _soul_cairn_wind_gain := 0.0
var _ashlands_wind_gain := 0.0
var _ashstorm_light_gain := 0.0
var _forest_pine_wind_gain := 0.0
var _volcanic_thunder_gain := 0.0
var _exposure := 1.0
var _audible := not Engine.is_editor_hint()
var _audio_available := true
var _thunder_generation := 0
var _weather_bus := StringName()
var _shelter_filter: AudioEffectLowPassFilter
var _cutoff := OPEN_CUTOFF
var _spatial_thunder: Dictionary[AudioStreamPlayer3D, Vector3] = {}


func _ready() -> void:
	_thunder_random.randomize()
	if DisplayServer.get_name() == "headless":
		_audio_available = false
		_audible = false
		set_process(false)
		return
	_random.randomize()
	_create_weather_bus()
	_wind = _make_weather_voice(WIND, "Wind")
	_rain = _make_weather_voice(DRIZZLE_BED, "Rain")
	_storm_rain = _make_weather_voice(STORM_RAIN_BED, "StormRainBed")
	_magic_storm_rain = _make_weather_voice(MAGIC_STORM_RAIN_BED, "StormCallRainBed")
	_blowing_grass_rain = _make_weather_voice(STORM_RAIN_BED, "BlowingGrassRainBed")
	_snow_bed = _make_weather_voice(LIGHT_SNOW_BED, "SnowBed")
	_blizzard_bed = _make_weather_voice(HEAVY_SNOW_BED, "HeavySnowBed")
	_helgen_attack_bed = _make_weather_voice(HEAVY_SNOW_BED, "HelgenAttackBed")
	_soul_cairn_wind = _make_weather_voice(SOUL_CAIRN_WIND_BED, "SoulCairnWind")
	_ashlands_wind = _make_weather_voice(ASHLANDS_WIND_BED, "AshlandsWind")
	_ashstorm_light = _make_weather_voice(ASHSTORM_LIGHT_BED, "AshstormLight")
	_forest_pine_wind = _make_weather_voice(FOREST_PINE_WIND_BED, "ForestPineWind")
	_volcanic_thunder = _make_weather_voice(WEATHER_THUNDER_CUES[0], "VolcanicTundraThunder", false)
	_mountain_gusts.append(_make_weather_voice(WIND, "BlizzardDayGust", false))
	_mountain_gusts.append(_make_weather_voice(WIND, "BlizzardGust", false))


func _create_weather_bus() -> void:
	var bus_index := AudioServer.bus_count
	AudioServer.add_bus(bus_index)
	_weather_bus = StringName("WeatherAcoustics_%d" % get_instance_id())
	AudioServer.set_bus_name(bus_index, _weather_bus)
	_shelter_filter = AudioEffectLowPassFilter.new()
	_shelter_filter.cutoff_hz = OPEN_CUTOFF
	_shelter_filter.resonance = 0.58
	AudioServer.add_bus_effect(bus_index, _shelter_filter)


func _make_weather_voice(sound: AudioStreamOggVorbis, label: String, looping: bool = true) -> AudioStreamPlayer:
	var player := AudioStreamPlayer.new()
	player.name = label
	var loop := sound.duplicate() as AudioStreamOggVorbis
	loop.loop = looping
	player.stream = loop
	player.volume_db = -80.0
	player.bus = _weather_bus
	add_child(player)
	_weather_voices.append(player)
	return player


func set_audible(enabled: bool) -> void:
	enabled = enabled and _audio_available
	if _audible == enabled:
		return
	_audible = enabled
	if not enabled:
		_stop_sound()


func _stop_sound() -> void:
	_thunder_generation += 1
	_rain_gain = 0.0
	_wind_gain = 0.0
	_storm_rain_gain = 0.0
	_magic_storm_rain_gain = 0.0
	_blowing_grass_rain_gain = 0.0
	_snow_bed_gain = 0.0
	_blizzard_bed_gain = 0.0
	_helgen_attack_gain = 0.0
	_soul_cairn_wind_gain = 0.0
	_ashlands_wind_gain = 0.0
	_ashstorm_light_gain = 0.0
	_forest_pine_wind_gain = 0.0
	_volcanic_thunder_gain = 0.0
	_gust_remaining = Vector2.ZERO
	_spatial_thunder.clear()
	for child in get_children(true):
		var voice := child as AudioStreamPlayer
		if voice:
			voice.stop()
			if voice not in _weather_voices:
				voice.queue_free()
		elif child is AudioStreamPlayer3D:
			child.stop()
			child.queue_free()


func _exit_tree() -> void:
	_stop_sound()
	var bus_index := AudioServer.get_bus_index(_weather_bus)
	if bus_index > 0:
		AudioServer.remove_bus(bus_index)
	_weather_bus = StringName()
	_shelter_filter = null


## Rain, snow and exposure are fractions. Wind speed is in metres per second.
func set_weather(rain: float, snow: float, wind_speed: float, exposure: float = 1.0) -> void:
	_exposure = clampf(exposure, 0.0, 1.0)
	var air := clampf(wind_speed / 19.0, 0.0, 1.0)
	_wind_target = (0.035 + 0.54 * air + 0.09 * clampf(snow, 0.0, 1.0)) * lerpf(0.16, 1.0, _exposure)
	_rain_target = 0.62 * pow(clampf(rain, 0.0, 1.0), 0.8) * lerpf(0.23, 1.0, _exposure)
	_storm_rain_target = 0.0
	_magic_storm_rain_target = 0.0
	_blowing_grass_rain_target = 0.0
	_snow_bed_target = 0.0
	_blizzard_bed_target = 0.0
	_helgen_attack_target = 0.0
	_soul_cairn_wind_target = 0.0
	_ashlands_wind_target = 0.0
	_ashstorm_light_target = 0.0
	_forest_pine_wind_target = 0.0
	_volcanic_thunder_target = 0.0
	_gust_target = Vector2.ZERO


## Type 1 SNAM loops use the precipitation gates. Type 0 ambience and type 2
## gusts crossfade with their parent weather, even before the particles start.
func set_weather_fields(fields: Dictionary, wind_speed: float, exposure: float,
		ambient_fields: Dictionary = {}, hour: float = 12.0,
		player_in_interior: bool = false) -> void:
	_exposure = clampf(exposure, 0.0, 1.0)
	var rain := 0.0
	var storm_rain := 0.0
	for record: int in fields:
		var weights: Vector3 = fields[record]
		var particle_record: int = RECORDS.PARTICLES.get(record, 0)
		if particle_record == RECORDS.STORM_RAIN:
			storm_rain = maxf(storm_rain, RECORDS.precipitation_envelope(weights.x, true))
		elif particle_record == RECORDS.RAIN and record != RECORDS.TEST_CLOUDY_RAIN:
			rain = maxf(rain, RECORDS.precipitation_envelope(weights.x, false))
	var snow := 0.0
	var blizzard := 0.0
	var volcanic := clampf(float(ambient_fields.get(RECORDS.VOLCANIC_RAIN, 0.0)), 0.0, 1.0)
	if ambient_fields.is_empty():
		var ordinary: Vector3 = fields.get(RECORDS.CAMERA_SNOW, Vector3.ZERO)
		var heavy: Vector3 = fields.get(0x0C8221, Vector3.ZERO)
		snow = RECORDS.precipitation_envelope(ordinary.y, false)
		blizzard = RECORDS.precipitation_envelope(heavy.y, true)
	else:
		snow = _shared_ambience_weight(ambient_fields, LIGHT_SNOW_WEATHERS)
		blizzard = clampf(float(ambient_fields.get(0x0C8221, 0.0)), 0.0, 1.0)

	var precipitation_exposure := lerpf(0.23, 1.0, _exposure)
	_rain_target = rain * db_to_linear(RAIN_DRIZZLE_DB) * precipitation_exposure
	_storm_rain_target = storm_rain * db_to_linear(RAIN_STORM_DB) * precipitation_exposure
	_magic_storm_rain_target = float(ambient_fields.get(RECORDS.MAGIC_STORM_WEATHER, 0.0)) \
			* db_to_linear(RAIN_STORM_DB) * precipitation_exposure
	_blowing_grass_rain_target = float(ambient_fields.get(RECORDS.BLOWING_GRASS_WEATHER, 0.0)) \
			* db_to_linear(RAIN_STORM_DB) * precipitation_exposure
	_snow_bed_target = snow * db_to_linear(SNOW_BED_DB) * precipitation_exposure
	_blizzard_bed_target = blizzard * db_to_linear(SNOW_BED_DB) * precipitation_exposure
	_helgen_attack_target = float(ambient_fields.get(RECORDS.HELGEN_ATTACK, 0.0)) \
			* db_to_linear(HELGEN_ATTACK_DB) * precipitation_exposure
	var wind_exposure := lerpf(0.16, 1.0, _exposure)
	_wind_target = smoothstep(1.0, 18.0, wind_speed) * db_to_linear(WORLD_WIND_DB) * wind_exposure
	_soul_cairn_wind_target = _shared_ambience_weight(ambient_fields, SOUL_CAIRN_WIND_WEATHERS) \
			* db_to_linear(SOUL_CAIRN_WIND_DB) * wind_exposure
	_ashlands_wind_target = _shared_ambience_weight(ambient_fields, ASHLANDS_WIND_WEATHERS) \
			* db_to_linear(ASHLANDS_WIND_DB) * wind_exposure
	_ashstorm_light_target = _shared_ambience_weight(ambient_fields, ASHSTORM_LIGHT_WEATHERS) \
			* db_to_linear(ASHSTORM_LIGHT_DB) * precipitation_exposure
	# SOUN 00012EA2 resolves to one outdoor-only forest wind descriptor.
	var forest_pine_weight := _shared_ambience_weight(ambient_fields, FOREST_PINE_WIND_WEATHERS)
	_forest_pine_wind_target = 0.0 if player_in_interior else \
			forest_pine_weight * db_to_linear(FOREST_PINE_WIND_DB) * wind_exposure
	_volcanic_thunder_target = volcanic * db_to_linear(THUNDER_DB) * lerpf(0.44, 1.0, _exposure)
	var gust_exposure := lerpf(0.13, 1.0, _exposure)
	var daytime := hour >= 8.0 and hour <= 20.0
	_gust_target.x = blizzard * db_to_linear(GUST_DB.x) * gust_exposure if daytime else 0.0
	_gust_target.y = blizzard * db_to_linear(GUST_DB.y) * gust_exposure


static func _shared_ambience_weight(weather_mix: Dictionary, records: Array) -> float:
	var weight := 0.0
	for record: int in records:
		weight += float(weather_mix.get(record, 0.0))
	return clampf(weight, 0.0, 1.0)


func _process(delta: float) -> void:
	if not _audible:
		return
	var blend := 1.0 - exp(-2.4 * delta)
	var target_cutoff := SHELTER_CUTOFF * pow(OPEN_CUTOFF / SHELTER_CUTOFF, _exposure)
	_cutoff = lerpf(_cutoff, target_cutoff, blend)
	if not is_equal_approx(_shelter_filter.cutoff_hz, _cutoff):
		_shelter_filter.cutoff_hz = _cutoff
	_wind_gain = lerpf(_wind_gain, _wind_target, blend)
	_rain_gain = lerpf(_rain_gain, _rain_target, blend)
	_storm_rain_gain = lerpf(_storm_rain_gain, _storm_rain_target, blend)
	_magic_storm_rain_gain = lerpf(_magic_storm_rain_gain, _magic_storm_rain_target, blend)
	_blowing_grass_rain_gain = lerpf(_blowing_grass_rain_gain, _blowing_grass_rain_target, blend)
	_snow_bed_gain = lerpf(_snow_bed_gain, _snow_bed_target, blend)
	_blizzard_bed_gain = lerpf(_blizzard_bed_gain, _blizzard_bed_target, blend)
	_helgen_attack_gain = lerpf(_helgen_attack_gain, _helgen_attack_target, blend)
	_soul_cairn_wind_gain = lerpf(_soul_cairn_wind_gain, _soul_cairn_wind_target, blend)
	_ashlands_wind_gain = lerpf(_ashlands_wind_gain, _ashlands_wind_target, blend)
	_ashstorm_light_gain = lerpf(_ashstorm_light_gain, _ashstorm_light_target, blend)
	_forest_pine_wind_gain = lerpf(_forest_pine_wind_gain, _forest_pine_wind_target, blend)
	_volcanic_thunder_gain = lerpf(_volcanic_thunder_gain, _volcanic_thunder_target, blend)
	_mix_voice(_wind, _wind_gain)
	_mix_voice(_rain, _rain_gain)
	_mix_voice(_storm_rain, _storm_rain_gain)
	_mix_voice(_magic_storm_rain, _magic_storm_rain_gain)
	_mix_voice(_blowing_grass_rain, _blowing_grass_rain_gain)
	_mix_voice(_snow_bed, _snow_bed_gain)
	_mix_voice(_blizzard_bed, _blizzard_bed_gain)
	_mix_voice(_helgen_attack_bed, _helgen_attack_gain)
	_mix_voice(_soul_cairn_wind, _soul_cairn_wind_gain)
	_mix_voice(_ashlands_wind, _ashlands_wind_gain)
	_mix_voice(_ashstorm_light, _ashstorm_light_gain)
	_mix_voice(_forest_pine_wind, _forest_pine_wind_gain, false)
	if _volcanic_thunder_gain > SILENT_GAIN and not _volcanic_thunder.playing:
		_volcanic_thunder.stream = _next_thunder_cue()
		_volcanic_thunder.pitch_scale = _distant_thunder_pitch()
	_mix_voice(_volcanic_thunder, _volcanic_thunder_gain, false)
	for index in _mountain_gusts.size():
		_mix_gust(index, delta)
	if not _spatial_thunder.is_empty():
		var camera := get_viewport().get_camera_3d()
		if camera:
			var eye := camera.global_position
			for voice: AudioStreamPlayer3D in _spatial_thunder:
				voice.global_position = eye + _spatial_thunder[voice] * THUNDER_PAN_DISTANCE


func _mix_voice(player: AudioStreamPlayer, gain: float, random_offset: bool = true) -> void:
	if gain <= SILENT_GAIN:
		if player.playing:
			player.stop()
		return
	player.volume_db = linear_to_db(gain)
	if not player.playing:
		player.play(_random.randf() * player.stream.get_length() if random_offset else 0.0)


func _mix_gust(index: int, delta: float) -> void:
	var voice := _mountain_gusts[index]
	var target := _gust_target[index]
	_gust_remaining[index] -= delta
	if _gust_remaining[index] <= 0.0 or not voice.playing:
		if target <= SILENT_GAIN:
			voice.stop()
			_gust_remaining[index] = 0.0
			return
		var duration: float = GUST_LENGTHS[_random.randi_range(0, GUST_LENGTHS.size() - 1)]
		voice.pitch_scale = _random.randf_range(0.95, 1.05)
		_gust_remaining[index] = duration / voice.pitch_scale
		_gust_length[index] = _gust_remaining[index]
		var offset := maxf(0.0, voice.stream.get_length() - duration)
		voice.volume_db = -80.0
		voice.play(_random.randf() * offset)
	var elapsed := _gust_length[index] - _gust_remaining[index]
	var envelope := smoothstep(0.0, 0.75, elapsed) * smoothstep(0.0, 0.85, _gust_remaining[index])
	voice.volume_db = linear_to_db(maxf(SILENT_GAIN, target * envelope))


func _next_cue_index(count: int, previous: int) -> int:
	var index := _thunder_random.randi_range(0, count - 1)
	return (index + 1) % count if index == previous else index


func _next_thunder_cue() -> AudioStreamOggVorbis:
	_last_thunder_cue = _next_cue_index(WEATHER_THUNDER_CUES.size(), _last_thunder_cue)
	return WEATHER_THUNDER_CUES[_last_thunder_cue]


func _distant_thunder_pitch() -> float:
	return 1.0 + _thunder_random.randf_range(-DISTANT_THUNDER_PITCH_VARIANCE, DISTANT_THUNDER_PITCH_VARIANCE)


## Start the ambient roll at the flash and return its busy time, including when muted.
func weather_thunder() -> float:
	var cue := _next_thunder_cue()
	var pitch := _distant_thunder_pitch()
	if _audible and is_inside_tree():
		var gain := db_to_linear(THUNDER_DB) * lerpf(0.44, 1.0, _exposure)
		_play_ambient_thunder(cue, pitch, linear_to_db(gain))
	return cue.get_length() / pitch


func set_thunder_records(current: int, outgoing: int, raining: bool, reset: bool = false) -> void:
	for key in _thunder_slots.keys():
		if reset or (key.x != current and key.x != outgoing):
			var slot := _thunder_slots[key]
			if is_instance_valid(slot.voice):
				slot.voice.stop()
				slot.voice.queue_free()
			_thunder_slots.erase(key)

	for record: int in [outgoing, current]:
		if not RECORDS.has_thunder(record):
			continue
		_register_thunder(Vector2i(record, RECORDS.THUNDER_DISTANT), raining)
		if record == RECORDS.MAGIC_STORM_WEATHER:
			_register_thunder(Vector2i(record, RECORDS.THUNDER_EXTRA), true)


func _register_thunder(key: Vector2i, eligible: bool) -> void:
	if _thunder_slots.has(key):
		return
	var slot := ThunderSlot.new()
	_thunder_slots[key] = slot
	# A condition failure keeps a registered slot without a playable voice.
	if not eligible:
		return
	var attenuation_steps := 1200
	match key.y:
		RECORDS.THUNDER_EXTRA:
			_last_extra_cue = _next_cue_index(EXTRA_THUNDER_CUES.size(), _last_extra_cue)
			slot.stream = EXTRA_THUNDER_CUES[_last_extra_cue]
			slot.label = "ExtraWeatherThunder"
			slot.pitch_variance = EXTRA_THUNDER_PITCH_VARIANCE
			attenuation_steps = 800
		_:
			slot.stream = _next_thunder_cue()
			slot.label = "DistantWeatherThunder"
			slot.pitch_variance = DISTANT_THUNDER_PITCH_VARIANCE
	slot.attenuation_db = THUNDER_DB - 0.01 * _thunder_random.randi_range(0, attenuation_steps - 1)


func advance_weather_thunder(delta: float, effects: Dictionary, controls: Dictionary,
		event_random: RandomNumberGenerator) -> float:
	_thunder_clock_ms += delta * 1000.0
	if _thunder_slots.is_empty():
		return 0.0
	var now := floori(_thunder_clock_ms)
	var flash := 0.0
	for key in _thunder_slots:
		var slot := _thunder_slots[key]
		if slot.stream == null or _thunder_clock_ms < slot.busy_until_ms or now <= slot.next_poll_ms:
			continue
		if is_instance_valid(slot.voice) and slot.voice.playing:
			continue
		slot.next_poll_ms = now + THUNDER_POLL_MS
		var frequency_byte := roundi((1.0 - float(controls[key.x].thunder_frequency)) * 255.0)
		if frequency_byte <= 0 or event_random.randi_range(0, frequency_byte * _thunder_slots.size() - 1) != 0:
			continue
		var strength: Vector3 = effects.get(key.x, Vector3.ZERO)
		if strength.z <= 0.0:
			continue
		var pitch := 1.0 + _thunder_random.randf_range(-slot.pitch_variance, slot.pitch_variance)
		slot.busy_until_ms = _thunder_clock_ms + 1000.0 * slot.stream.get_length() / pitch
		if _audible and is_inside_tree():
			var weight := floorf(strength.z * 1000.0) * 0.001
			var gain := db_to_linear(slot.attenuation_db) * weight * lerpf(0.44, 1.0, _exposure)
			slot.voice = _play_ambient_thunder(slot.stream, pitch, linear_to_db(maxf(0.0001, gain)), slot.label)
		flash = strength.z
	return flash


## Spatial thunder for an authored strike with a known distance and bearing.
func thunder(distance_m: float, direction: Vector3 = Vector3.ZERO) -> void:
	if not _audible or not is_inside_tree():
		return
	var generation := _thunder_generation
	var distance := maxf(distance_m, 0.0)
	await get_tree().create_timer(distance / SOUND_SPEED_MPS, false).timeout
	if generation != _thunder_generation or not _audible or not is_inside_tree():
		return
	var distant_fraction := smoothstep(400.0, 1500.0, distance)
	var sound := FAR_THUNDER if _random.randf() < distant_fraction else NEAR_THUNDER
	var pitch := _random.randf_range(0.87, 1.09) * lerpf(1.0, 0.94, distant_fraction)
	var distance_gain := 0.93 / (1.0 + distance / 1250.0)
	var volume := linear_to_db(distance_gain * lerpf(0.44, 1.0, _exposure))
	var camera := get_viewport().get_camera_3d()
	var bearing := Vector3(direction.x, 0.12, direction.z)
	if not Engine.is_editor_hint() and camera and Vector2(direction.x, direction.z).length_squared() > 0.002:
		_play_spatial_thunder(sound, pitch, volume, bearing.normalized(), camera.global_position)
		return
	_play_ambient_thunder(sound, pitch, volume)


func _play_ambient_thunder(sound: AudioStreamOggVorbis, pitch: float, volume: float,
		label: String = "AmbientThunderRoll") -> AudioStreamPlayer:
	var voice := AudioStreamPlayer.new()
	voice.name = label
	voice.stream = sound
	voice.pitch_scale = pitch
	voice.volume_db = volume
	voice.bus = _weather_bus
	add_child(voice, true, Node.INTERNAL_MODE_BACK)
	voice.finished.connect(voice.queue_free)
	voice.play()
	return voice


func _play_spatial_thunder(sound: AudioStreamOggVorbis, pitch: float, volume: float, bearing: Vector3, eye: Vector3) -> void:
	var voice := AudioStreamPlayer3D.new()
	voice.name = "ThunderRoll"
	voice.top_level = true
	voice.attenuation_model = AudioStreamPlayer3D.ATTENUATION_DISABLED
	voice.attenuation_filter_cutoff_hz = 20500.0
	voice.panning_strength = 0.58
	voice.stream = sound
	voice.pitch_scale = pitch
	voice.volume_db = volume
	voice.bus = _weather_bus
	add_child(voice, true, Node.INTERNAL_MODE_BACK)
	voice.global_position = eye + bearing * THUNDER_PAN_DISTANCE
	_spatial_thunder[voice] = bearing
	voice.finished.connect(_retire_spatial_thunder.bind(voice))
	voice.play()


func _retire_spatial_thunder(voice: AudioStreamPlayer3D) -> void:
	_spatial_thunder.erase(voice)
	voice.queue_free()
