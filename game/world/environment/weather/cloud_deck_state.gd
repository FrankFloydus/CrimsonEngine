@tool
extends RefCounted
## Keeps an interrupted sky front at every hour key, including artwork variants.

const Data := preload("cloud_layers_data.gd")
const WeatherFXRecords := preload("weather_fx_records.gd")
const SLOT_COUNT := Data.SLOT_COUNT
const ART_CAPACITY := 80
const DRAW_ORDER := [0, 1, 2, 3, 4, 5, 6, 7, 11, 27, 8, 9, 10, 12, 13, 14,
		15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 28]
const SLICES := {&"cirrocumulus": 0, &"cirrus": 1, &"upper_mixed": 2, &"broken": 3,
		&"broken_dense": 4, &"overcast": 5, &"scud": 6, &"lower_bank_strip": 7, &"fill": 0,
		&"veiled_membrane": 18, &"veiled_trim": 19}
const HORIZON_SLICE := 8
const SNOW_SLICE := 12
const WET_SLICES := {5: 13, 6: 14, 12: 15}
const THUNDER_SLICE := 16
# Projection role that samples the regular scud atlas with storm geometry.
const THUNDER_SCUD_SLICE := 17
const SNOW_VARIANT := 64
const WET_VARIANT := 128
const THUNDER_VARIANT := 256
const RAIN_GEOMETRY := 512
const SNOW_SCUD_VARIANT := 1024
const CLEAR_CLOUD_VARIANT := 2048
const THUNDER_SCUD_VARIANT := 4096
const SOURCE_CLOUDS_01 := 8192
const SOURCE_CLOUDS_LOWER_03 := 16384
const WET_SCUD_SLICE := 14
const RAIN_SLICE_OFFSET := 32
const CLEAR_CLOUD_SLICE_OFFSET := 64
# Shader selectors for uniform reference inputs that do not use the cloud atlas.
const MISSING_SOURCE_TEXTURE := 128
const CONSTANT_ALPHA_TEXTURE := 129
const WET_PROFILES := {
	&"rain": Vector4(1, 0, 0, 0), &"thunderstorm": Vector4(0, 1, 0, 0),
	&"snow": Vector4(0, 0, 1, 0), &"blizzard": Vector4(0, 0, 0, 1),
}
# Clouds::Update integrates the normalized record speeds in tenths of a UV unit.
const DRIFT_SCALE := 0.1
# The atmosphere provides the incident brightness. These baselines keep
# per-slot variation and hue without applying the day/night curve twice.
const LEGACY_COLOR_PHASES := 4
const PHASE_LUMINANCE := [0.045, 0.37, 0.54, 0.26]

var offsets := PackedVector2Array()
var _start_motion := PackedVector2Array()
var _end_motion := PackedVector2Array()
var _target_slots := PackedByteArray()
var _start: Dictionary[int, PackedVector4Array] = {}
var _start_weights: Dictionary[int, float] = {}
var _end: Dictionary[int, PackedVector4Array] = {}
var _keys_by_slot: Array[PackedInt32Array] = []
var _slot_ids := PackedInt32Array()
var _slot_parameters := PackedVector4Array()
var _art_slices := PackedInt32Array()
var _art_tracks := PackedVector4Array()
var _record_slot_colors := PackedVector4Array()
var _slot_bands := PackedVector4Array()
var _slot_uv_layout := PackedVector4Array()
var _bound_material := RID()
var _wet_from := Vector4.ZERO
var _wet_to := Vector4.ZERO
var _active_count := 0
var _source_grade := false


func _init() -> void:
	offsets.resize(SLOT_COUNT)
	_start_motion.resize(SLOT_COUNT)
	_end_motion.resize(SLOT_COUNT)
	_target_slots.resize(SLOT_COUNT)
	_keys_by_slot.resize(SLOT_COUNT)
	_slot_ids.resize(SLOT_COUNT)
	_slot_parameters.resize(SLOT_COUNT)
	_art_slices.resize(ART_CAPACITY)
	_art_tracks.resize(ART_CAPACITY)
	_record_slot_colors.resize(SLOT_COUNT)
	for layout: Dictionary in Data.SLOT_LAYOUT:
		var altitude: Vector2 = layout.altitude
		var sector: Vector2 = layout.sector
		var repeats: Vector2 = layout.repeats
		_slot_bands.append(Vector4(altitude.x, altitude.y, sector.x, sector.y * 0.5))
		_slot_uv_layout.append(Vector4(repeats.x, repeats.y, float(layout.projection == &"belt"), 0.0))


func transition_to(record_id: int, kind: StringName, fraction: float) -> void:
	var snapshot: Dictionary[int, PackedVector4Array] = {}
	var snapshot_weights: Dictionary[int, float] = {}
	for slot in SLOT_COUNT:
		for key: int in _keys_by_slot[slot]:
			var weight := _material_weight(key, fraction)
			if weight <= 0.0:
				continue
			# Snapshot the actual displayed binding. An interrupted request
			# that failed must not introduce its pending fallback on retarget.
			var displayed := _displayed_key(key, slot, fraction, _source_grade)
			if displayed < 0:
				continue
			var phases := PackedVector4Array()
			for phase in 8:
				var value := _track(_start, key, phase).lerp(_track(_end, key, phase), fraction)
				phases.append(_track(snapshot, displayed, phase) + value)
			snapshot[displayed] = phases
			snapshot_weights[displayed] = snapshot_weights.get(displayed, 0.0) + weight
	_start = snapshot
	_start_weights = snapshot_weights
	_end.clear()
	_wet_from = _wet_from.lerp(_wet_to, fraction)
	# The test weather emits rain but its upper sky meshes carry only constant inputs.
	_wet_to = Vector4.ZERO if record_id == WeatherFXRecords.TEST_CLOUDY_RAIN else WET_PROFILES.get(kind, Vector4.ZERO)
	var is_wet := _wet_to != Vector4.ZERO
	for slot in SLOT_COUNT:
		_start_motion[slot] = _start_motion[slot].lerp(_end_motion[slot], fraction)
		_end_motion[slot] = _start_motion[slot]
	_target_slots.fill(0)

	var sheet_masks := Data.record_sheet_masks(record_id, kind)
	for row: Dictionary in Data.profile(record_id, kind):
		var slot: int = row.slot
		var key: int = row.index
		if sheet_masks.x & (1 << slot):
			key |= SOURCE_CLOUDS_01
		elif sheet_masks.y & (1 << slot):
			key |= SOURCE_CLOUDS_LOWER_03
		var clear_upper := kind == &"clear" and slot <= 7
		# The installed overcast-snow record uses the same cloud family on
		# its apron, cap and lower shell. Storm snow uses the distinct winter
		# overcast material on those same pieces.
		if slot == 27 and kind == &"snow":
			key |= SNOW_SCUD_VARIANT
		elif kind == &"blizzard" and ((slot >= 8 and slot <= 11) or slot == 27):
			key |= SNOW_VARIANT
		if is_wet:
			key |= WET_VARIANT
		if kind in [&"rain", &"thunderstorm"]:
			key |= RAIN_GEOMETRY
		if kind == &"thunderstorm":
			if row.family == &"overcast":
				key |= THUNDER_VARIANT
			elif row.family == &"scud":
				key |= THUNDER_SCUD_VARIANT
		if clear_upper or (kind == &"clear" and slot >= 15 and slot <= 26):
			key |= CLEAR_CLOUD_VARIANT
		var phases := PackedVector4Array()
		for phase in 4:
			var alpha: float = row.opacity[phase]
			var record_tint: Color = row.tint[phase]
			var tint := Vector3(record_tint.r, record_tint.g, record_tint.b) if is_wet else _relative_light(record_tint, phase)
			if clear_upper and phase == 2 and slot >= 3:
				# Clear's midday cirrus and broken upper clouds carry less diffuse light.
				tint *= 0.76 if slot <= 5 else 0.86
			phases.append(Vector4(tint.x * alpha, tint.y * alpha, tint.z * alpha, alpha))
		for phase in 4:
			var alpha: float = row.opacity[phase]
			var tint: Color = row.tint[phase].linear_to_srgb()
			phases.append(Vector4(tint.r, tint.g, tint.b, alpha))
		_end[key] = phases
		_target_slots[slot] = 1
		_end_motion[slot] = row.drift * DRIFT_SCALE
		# A newly visible projection already follows the incoming wind.
		# Keep its old velocity when this slot was present in the snapshot.
		if not _slot_survives(slot):
			_start_motion[slot] = _end_motion[slot]
	_index_tracks()


func _slot_survives(slot: int) -> bool:
	for key: int in _keys_by_slot[slot]:
		if _start.has(key):
			return true
	return false


func _index_tracks() -> void:
	for slot in SLOT_COUNT:
		_keys_by_slot[slot] = PackedInt32Array()
	for key: int in _start:
		var slot: int = Data.LAYER_KEYS[key % SNOW_VARIANT][0]
		_keys_by_slot[slot].append(key)
	for key: int in _end:
		if not _start.has(key):
			var slot: int = Data.LAYER_KEYS[key % SNOW_VARIANT][0]
			_keys_by_slot[slot].append(key)


func _track(tracks: Dictionary[int, PackedVector4Array], key: int, phase: int) -> Vector4:
	return tracks[key][phase] if tracks.has(key) else Vector4.ZERO


func _material_weight(key: int, fraction: float) -> float:
	return lerpf(_start_weights.get(key, 0.0), float(_end.has(key)), fraction)


func _relative_light(color: Color, phase: int) -> Vector3:
	var brightness := maxf(0.001, color.get_luminance())
	var magnitude := clampf(sqrt(brightness / PHASE_LUMINANCE[phase]), 0.65, 1.35)
	var hue := Vector3(color.r, color.g, color.b) / brightness
	hue = hue.clamp(Vector3(0.36, 0.36, 0.36), Vector3(1.62, 1.62, 1.62))
	return Vector3.ONE.lerp(hue, 0.56) * magnitude


func _slice(key: int) -> int:
	var layer: Array = Data.LAYER_KEYS[key % SNOW_VARIANT]
	var family: StringName = layer[1]
	if family == &"missing_source_texture":
		return MISSING_SOURCE_TEXTURE
	if family == &"constant_alpha":
		return CONSTANT_ALPHA_TEXTURE
	var slice := SNOW_SLICE if key & SNOW_VARIANT else int(SLICES.get(family, HORIZON_SLICE))
	if family == &"horizon":
		slice += int(Data.SLOT_LAYOUT[layer[0]].atlas_row)
	# A negative slice selects the wet projection in the shader. Wet media may have
	# dedicated optical artwork; distant banks and fill share their existing atlas.
	if key & WET_VARIANT:
		var wet_slice := THUNDER_SLICE if key & THUNDER_VARIANT else int(WET_SLICES.get(slice, slice))
		if key & THUNDER_SCUD_VARIANT:
			wet_slice = THUNDER_SCUD_SLICE
		elif key & SNOW_SCUD_VARIANT:
			wet_slice = WET_SCUD_SLICE
		if key & RAIN_GEOMETRY:
			wet_slice += RAIN_SLICE_OFFSET
		return -wet_slice - 1
	return slice + CLEAR_CLOUD_SLICE_OFFSET if key & CLEAR_CLOUD_VARIANT else slice


func _record_slice(key: int) -> int:
	# These original project sheets match the reference DDS families' brightness,
	# alpha distribution and spatial scale. Select them by the record's texture.
	if key & SOURCE_CLOUDS_01:
		return WET_SCUD_SLICE
	if key & SOURCE_CLOUDS_LOWER_03:
		return WET_SLICES[5]
	var slice := _slice(key)
	if slice >= MISSING_SOURCE_TEXTURE:
		return slice
	if slice < 0:
		var wet_slice := -slice - 1
		if wet_slice >= RAIN_SLICE_OFFSET:
			wet_slice -= RAIN_SLICE_OFFSET
		return WET_SCUD_SLICE if wet_slice == THUNDER_SCUD_SLICE else wet_slice
	return slice - CLEAR_CLOUD_SLICE_OFFSET if slice >= CLEAR_CLOUD_SLICE_OFFSET else slice


func _displayed_key(key: int, slot: int, fraction: float, source_grade: bool) -> int:
	if not source_grade or fraction >= 1.0 or Data.LAYER_KEYS[key % SNOW_VARIANT][1] != &"missing_source_texture" or not _end.has(key):
		return key
	# The async request leaves the previous texture on that slot. The
	# steady loader provides the default texel after the front settles.
	var retained := -1
	var strongest_weight := 0.0
	for outgoing: int in _keys_by_slot[slot]:
		var weight: float = _start_weights.get(outgoing, 0.0)
		if weight > strongest_weight:
			retained = outgoing
			strongest_weight = weight
	return retained


## Blend each slot's motion over a frame and keep UVs precise over long sessions.
func advance(delta: float, old_fraction: float, fraction: float, blending_seconds: float, gain: float) -> bool:
	if gain == 0.0 or delta <= 0.0:
		return false
	var has_travel := false
	for slot in SLOT_COUNT:
		var leaving := _target_slots[slot] == 0
		if _keys_by_slot[slot].is_empty() or (leaving and old_fraction >= 1.0):
			continue
		# An outgoing-only slot moves at its existing speed until its coverage
		# reaches zero. It has no settled part when a frame finishes the front.
		var moving_seconds := blending_seconds if leaving and fraction >= 1.0 else delta
		var after := _start_motion[slot].lerp(_end_motion[slot], fraction)
		var before := _start_motion[slot].lerp(_end_motion[slot], old_fraction)
		var travel := (after * moving_seconds + (before - after) * (0.5 * blending_seconds)) * gain
		if travel == Vector2.ZERO:
			continue
		has_travel = true
		var offset := offsets[slot] + travel
		offset.x = fposmod(offset.x, 1.0)
		offset.y = fposmod(offset.y, 1.0)
		offsets[slot] = offset
	return has_travel


func sample(sky: ShaderMaterial, phase: Vector3, fraction: float, source_grade: bool = false) -> void:
	_source_grade = source_grade
	if _bound_material != sky.get_rid():
		_bound_material = sky.get_rid()
		sky.set_shader_parameter(&"cloud_slot_bands", _slot_bands)
		sky.set_shader_parameter(&"cloud_slot_uv_layout", _slot_uv_layout)
	_active_count = 0
	var next_art := 0
	var phase_offset := LEGACY_COLOR_PHASES if source_grade else 0
	var first_phase := int(phase.x) + phase_offset
	var next_phase := int(phase.y) + phase_offset
	for slot_index in SLOT_COUNT:
		var slot: int = slot_index if source_grade else DRAW_ORDER[slot_index]
		var begin := next_art
		var slot_color := Vector4.ZERO
		for key: int in _keys_by_slot[slot]:
			var from := _track(_start, key, first_phase).lerp(_track(_start, key, next_phase), phase.z)
			var to := _track(_end, key, first_phase).lerp(_track(_end, key, next_phase), phase.z)
			var art := from.lerp(to, fraction)
			var weight := _material_weight(key, fraction) if source_grade else art.w
			if weight <= 0.0001:
				continue
			var displayed := _displayed_key(key, slot, fraction, source_grade)
			if displayed < 0:
				continue
			var slice := _record_slice(displayed) if source_grade else _slice(displayed)
			if source_grade:
				slot_color += art
				art = Vector4(weight, 0.0, 0.0, 0.0)
			# Coalesce weather records that share the same texture and projection.
			var item := begin
			while item < next_art and _art_slices[item] != slice:
				item += 1
			if item < next_art:
				_art_tracks[item] += art
			elif item < ART_CAPACITY:
				_art_slices[item] = slice
				_art_tracks[item] = art
				next_art += 1
		if next_art != begin:
			_slot_ids[_active_count] = slot
			_slot_parameters[_active_count] = Vector4(offsets[slot].x, offsets[slot].y, begin, next_art - begin)
			_record_slot_colors[_active_count] = slot_color
			_active_count += 1
	sky.set_shader_parameter(&"wet_cloud_profiles", _wet_from.lerp(_wet_to, fraction))
	sky.set_shader_parameter(&"rain_apron_offset", offsets[8])
	sky.set_shader_parameter(&"cloud_art_tracks", _art_tracks)
	sky.set_shader_parameter(&"cloud_record_colors", _record_slot_colors)
	sky.set_shader_parameter(&"cloud_art_slices", _art_slices)
	sky.set_shader_parameter(&"cloud_slot_ids", _slot_ids)
	sky.set_shader_parameter(&"cloud_slot_parameters", _slot_parameters)
	sky.set_shader_parameter(&"cloud_active_slots", _active_count)


func sync_offsets(sky: ShaderMaterial) -> void:
	sky.set_shader_parameter(&"rain_apron_offset", offsets[8])
	for i in _active_count:
		var offset := offsets[_slot_ids[i]]
		var parameters := _slot_parameters[i]
		_slot_parameters[i] = Vector4(offset.x, offset.y, parameters.z, parameters.w)
	sky.set_shader_parameter(&"cloud_slot_parameters", _slot_parameters)
