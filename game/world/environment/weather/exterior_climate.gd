@tool
extends Resource
## Daylight timing and the fallback forecast for an exterior world.

const Variants := preload("res://world/environment/weather/regional_variants.gd")

const DEFAULT_SUNRISE := Vector2(5.5, 10.0)
const DEFAULT_SUNSET := Vector2(16.0, 20.5)
const DEFAULT_SUN_ALPHA_TRANSITION := 0.5

## Hours on the world clock, from the start to the end of the color transition.
@export var sunrise := DEFAULT_SUNRISE
## Start and end hours for the evening color transition.
@export var sunset := DEFAULT_SUNSET
## Extra hours of dawn color before sunrise and dusk color after sunset.
@export_range(0.0, 2.0, 0.05) var color_extension := 0.5
## Total duration of each disc fade, centered on the unextended sunrise and sunset.
@export_range(0.0, 4.0, 0.05) var sun_alpha_transition := DEFAULT_SUN_ALPHA_TRANSITION
## How frequently an automatic forecast draws weather. Higher values shorten the interval, from 23 game hours to 1.
@export_range(0, 255) var volatility := 50
## Near fog starts at these day/night distances in metres. The regional weather supplies the far distances.
@export var fog_near_distances := Vector2.ZERO
@export_group("Celestial visibility")
## Show the sun disc in the sky. Directional lighting continues when it is hidden.
@export var sun_disc_enabled := true
## Show the glow around the sun. Directional lighting continues when it is hidden.
@export var sun_glare_enabled := true
## Visibility multiplier for each moon. X controls the first moon and Y controls the second.
@export var moon_visibility := Vector2.ONE
## Number of game days per moon phase.
@export_range(0.1, 90.0, 0.1) var moon_phase_days := 3.0
## Sets the exterior’s sky art family.
@export_enum("Temperate", "Ethereal", "Rift", "Red Moon", "Ash") var sky_style := 0

@export_group("Fallback forecast")
## When Automatic finds no Region Area, allow the streaming world’s coast and elevation rules to choose the region.
@export var use_streaming_landmarks := true
## Region supplying representative weather records when no exact forecast is available.
@export var fallback_region := "pine_forest"
## Exact weather record ID and relative weight pairs, in forecast order.
@export var fallback_record_choices: Array[Vector2i] = []
## Clear, cloudy, fog, rain, thunder, snow and blizzard. Arbitrary nonnegative weights.
@export var fallback_weights := PackedFloat32Array([0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0])


func _validate_property(property: Dictionary) -> void:
	if property.name == &"fallback_region":
		property.hint = PROPERTY_HINT_ENUM
		property.hint_string = ",".join(PackedStringArray(Variants.region_keys()))


func color_windows() -> Vector4:
	if not _valid_time_windows():
		return Vector4(5.0, 10.0, 16.0, 21.0)
	return Vector4(maxf(0.0, sunrise.x - color_extension), sunrise.y,
			sunset.x, minf(24.0, sunset.y + color_extension))


func phase_keys(hour: float) -> Vector3:
	var windows := color_windows()
	var h := fposmod(hour, 24.0)
	var dawn_mid := (windows.x + windows.y) * 0.5
	var dusk_mid := (windows.z + windows.w) * 0.5
	if h < windows.x or h >= windows.w:
		return Vector3(0.0, 0.0, 0.0)
	if h < dawn_mid:
		return Vector3(0.0, 1.0, inverse_lerp(windows.x, dawn_mid, h))
	if h < windows.y:
		return Vector3(1.0, 2.0, inverse_lerp(dawn_mid, windows.y, h))
	if h < windows.z:
		return Vector3(2.0, 2.0, 0.0)
	if h < dusk_mid:
		return Vector3(2.0, 3.0, inverse_lerp(windows.z, dusk_mid, h))
	return Vector3(3.0, 0.0, inverse_lerp(dusk_mid, windows.w, h))


func fog_daylight(hour: float) -> float:
	var windows := color_windows()
	var h := fposmod(hour, 24.0)
	return minf(clampf(inverse_lerp(windows.x, windows.y, h), 0.0, 1.0),
			clampf(inverse_lerp(windows.w, windows.z, h), 0.0, 1.0))


## Keep the secondary night and lunar orbit aligned with the color clock.
func solar_horizon() -> Vector2:
	var windows := color_windows()
	var rise := (windows.x + windows.y) * 0.5
	var set_hour := (windows.z + windows.w) * 0.5
	if rise < 0.0 or set_hour > 24.0 or set_hour - rise < 0.25 or set_hour - rise > 23.75:
		return Vector2(7.5, 18.5)
	return Vector2(rise, set_hour)


func sun_visibility_window() -> Vector4:
	var dawn := (sunrise.x + sunrise.y) * 0.5
	var dusk := (sunset.x + sunset.y) * 0.5
	if not _valid_time_windows():
		dawn = (DEFAULT_SUNRISE.x + DEFAULT_SUNRISE.y) * 0.5
		dusk = (DEFAULT_SUNSET.x + DEFAULT_SUNSET.y) * 0.5
	var half_fade := minf(clampf(sun_alpha_transition, 0.0, 4.0), minf(dusk - dawn, 23.99 - (dusk - dawn))) * 0.5
	return Vector4(dawn - half_fade, dawn + half_fade, dusk - half_fade, dusk + half_fade)


func _valid_time_windows() -> bool:
	return 0.0 <= sunrise.x and sunrise.x < sunrise.y and sunrise.y <= sunset.x \
			and sunset.x < sunset.y and sunset.y <= 24.0


func weather_interval() -> float:
	return 1.0 + 22.0 * (255.0 - clampi(volatility, 0, 255)) / 255.0

