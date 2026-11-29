@tool
extends RefCounted

const Climate = preload("res://world/environment/weather/northern_climate.gd")
const FogData = preload("res://world/environment/weather/weather_fog_data.gd")
const AdditionalForecasts = preload("res://world/environment/weather/additional_regional_forecasts.tres")

## Weather entries from the winning REGN RDWT records in Dawnguard.esm.
## Native loading prepends entries, then sorts by descending weight.
## Each entry holds a weather form, weight, family, and aurora flag.
const REGION_FORECASTS := {
	&"coast": [ # REGN 0C5852 WeatherCoast
		[0x10A236, 35, &"cloudy", false],
		[0x10A234, 25, &"clear", false],
		[0x10A235, 15, &"fog", false],
		[0x04D7FB, 10, &"snow", false],
		[0x0C8221, 5, &"blizzard", false],
		[0x10E1E7, 5, &"cloudy", true],
		[0x10E1E8, 5, &"clear", true],
	],
	&"tundra": [ # REGN 0C5858 WeatherTundra
		[0x10A243, 45, &"cloudy", false],
		[0x10A240, 35, &"clear", false],
		[0x10A241, 5, &"thunderstorm", false],
		[0x10A242, 5, &"rain", false],
		[0x10E1ED, 5, &"cloudy", true],
		[0x10E1EE, 5, &"clear", true],
	],
	&"pine_forest": [ # REGN 02A72D WeatherPineForest
		[0x00081A, 35, &"clear", false],
		[0x012F89, 35, &"cloudy", false],
		[0x0C821E, 10, &"fog", false],
		[0x10E1F1, 5, &"cloudy", true],
		[0x10E1F2, 5, &"clear", true],
		[0x0C8220, 5, &"thunderstorm", false],
		[0x0C821F, 5, &"rain", false],
	],
	&"mountains": [ # REGN 04D7FD WeatherMountains
		[0x04D7FB, 45, &"snow", false],
		[0x10A245, 20, &"cloudy", false],
		[0x0C8221, 15, &"blizzard", false],
		[0x10A244, 10, &"clear", false],
		[0x10E1EF, 5, &"cloudy", true],
		[0x10E1F0, 5, &"clear", true],
	],
	&"snow_country": [ # REGN 0C5853 WeatherSnow
		[0x04D7FB, 35, &"snow", false],
		[0x10A245, 25, &"cloudy", false],
		[0x10A244, 20, &"clear", false],
		[0x0C8221, 10, &"blizzard", false],
		[0x10E1F0, 5, &"clear", true],
		[0x10E1EF, 5, &"cloudy", true],
	],
	&"marsh": [ # REGN 0C5855 WeatherTundraMarsh
		[0x10A233, 40, &"cloudy", false],
		[0x10A230, 20, &"clear", false],
		[0x10A232, 20, &"fog", false],
		[0x10A231, 10, &"rain", false],
		[0x10E1E6, 5, &"clear", true],
		[0x10E1E5, 5, &"cloudy", true],
	],
	&"volcanic_tundra": [ # REGN 0C5854 WeatherVolcanicTundra
		[0x10A7A8, 40, &"cloudy", false],
		[0x10A7A5, 30, &"clear", false],
		[0x10A7A7, 15, &"fog", false],
		[0x10A7A6, 5, &"rain", false],
		[0x10E1E4, 5, &"clear", true],
		[0x10E1E3, 5, &"cloudy", true],
	],
	&"fall_forest": [ # REGN 0C5857 WeatherFallForest
		[0x10A23B, 35, &"clear", false],
		[0x10A23F, 35, &"cloudy", false],
		[0x10A23E, 10, &"fog", false],
		[0x10A23D, 5, &"rain", false],
		[0x10A23C, 5, &"thunderstorm", false],
		[0x10E1EC, 5, &"clear", true],
		[0x10E1EB, 5, &"cloudy", true],
	],
	&"reach": [ # REGN 0C5856 WeatherReach
		[0x10A23A, 33, &"cloudy", false],
		[0x10A239, 32, &"fog", false],
		[0x10A237, 15, &"clear", false],
		[0x10A238, 10, &"rain", false],
		[0x10E1E9, 5, &"cloudy", true],
		[0x10E1EA, 5, &"clear", true],
	],
	&"wet_forest": [ # REGN 10474D WeatherFalkreath
		[0x0C821F, 35, &"rain", false],
		[0x0C821E, 35, &"fog", false],
		[0x0C8220, 20, &"thunderstorm", false],
		[0x00081A, 5, &"clear", false],
		[0x012F89, 5, &"cloudy", false],
	],
}


static var _weather_types := _index_weather_types()


static func _index_weather_types() -> Dictionary[int, Array]:
	var types: Dictionary[int, Array] = {0x106635: [&"fog", false], 0x10FE7E: [&"fog", false]}
	types[0x02001407] = [&"cloudy", false]
	types[0x02014551] = [&"rain", false]
	types[0x02018DBB] = [&"cloudy", false]
	types[0x02018DBC] = [&"cloudy", false]
	types[0x105F40] = [&"clear", false]
	types[0x00048C14] = [&"cloudy", false]
	types[0x0010FEF8] = [&"cloudy", false]
	types[0x04034CFB] = [&"cloudy", false]
	types[0x0401DFF5] = [&"cloudy", false]
	types[0x02010E0B] = [&"cloudy", true]
	types[0x02010E0E] = [&"cloudy", false]
	types[0x02010E0F] = [&"clear", false]
	types[0x02010E10] = [&"clear", true]
	types[0x00104AB4] = [&"snow", false]
	types[0x04018471] = [&"cloudy", false]
	types[0x0401D760] = [&"cloudy", false]
	types[0x04031AC0] = [&"cloudy", false]
	types[0x04032336] = [&"cloudy", false]
	types[0x040374B8] = [&"cloudy", true]
	types[0x040374B9] = [&"cloudy", true]
	types[0x040374BA] = [&"cloudy", true]
	types[0x0010D9EC] = [&"clear", false]
	types[0x000923FD] = [&"fog", false]
	types[0x00105942] = [&"fog", false]
	types[0x00105943] = [&"fog", false]
	types[0x00105944] = [&"fog", false]
	types[0x02006AEC] = [&"cloudy", false]
	types[0x00105945] = [&"fog", false]
	types[0x00105941] = [&"fog", false]
	types[0x0200F89C] = [&"clear", false]
	types[0x0200F89D] = [&"cloudy", true]
	types[0x02019599] = [&"cloudy", true]
	types[0x020195A0] = [&"cloudy", true]
	types[0x0200959F] = [&"clear", false]
	types[0x02018DBD] = [&"cloudy", false]
	types[0x000D4886] = [&"thunderstorm", false]
	types[0x0010C32F] = [&"thunderstorm", false]
	types[0x000D299E] = [&"cloudy", false]
	types[0x000D9329] = [&"cloudy", false]
	types[0x0010E3D4] = [&"clear", true]
	types[0x0010DA13] = [&"lighting_only", false]
	types[0x000ECC96] = [&"lighting_only", false]
	types[0x0005ED7A] = [&"lighting_only", false]
	types[0x0008282A] = [&"lighting_only", false]
	types[0x0008277A] = [&"lighting_only", false]
	types[0x00075491] = [&"lighting_only", false]
	types[0x0007548F] = [&"lighting_only", false]
	types[0x000AEE84] = [&"lighting_only", false]
	types[0x000777CF] = [&"lighting_only", false]
	types[0x00075DE5] = [&"lighting_only", false]
	types[0x0006ED5B] = [&"lighting_only", false]
	types[0x0006ED5A] = [&"lighting_only", false]
	types[0x0010199F] = [&"clear", false]
	types[0x0000015E] = [&"lighting_only", false]
	types[0x00101910] = [&"lighting_only", false]
	types[0x000A6858] = [&"lighting_only", false]
	types[0x0002E7AB] = [&"rain", false]
	for entries in REGION_FORECASTS.values():
		for entry in entries:
			types[entry[0]] = [entry[2], entry[3]]
	return types


static func region_keys() -> Array[StringName]:
	var keys: Array[StringName] = []
	keys.assign(REGION_FORECASTS.keys())
	keys.append_array(AdditionalForecasts.forecasts.keys())
	return keys


static func forecast_for(region: StringName) -> Array:
	if REGION_FORECASTS.has(region):
		return REGION_FORECASTS[region]
	var forecast = AdditionalForecasts.forecasts.get(region)
	return forecast_choices(forecast.choices) if forecast != null else []


static func forecast_choices(choices: Array[Vector2i]) -> Array:
	var entries: Array = []
	for choice in choices:
		var type := weather_type(choice.x)
		if choice.y > 0 and not type.is_empty():
			entries.append([choice.x, choice.y, type[0], type[1]])
	return entries


static func weather_type(record_id: int) -> Array:
	return _weather_types.get(record_id, [])


static func weather_record_options() -> Dictionary[int, StringName]:
	var options: Dictionary[int, StringName] = {}
	for record_id: int in _weather_types:
		var type := weather_type(record_id)
		var label: StringName = type[0]
		if type[1]:
			label = StringName(String(label) + "_aurora")
		options[record_id] = &"World Map" if record_id == 0x000A6858 else label
	return options


static func record_for(region: StringName, kind: StringName, aurora: bool) -> int:
	for entry in forecast_for(region):
		if entry[2] == kind and entry[3] == aurora:
			return entry[0]
	return 0


## The source distances map to Crimson world scale at 70 units per metre.
static func fog_for(record_id: int) -> Dictionary:
	var fog: Array = FogData.RECORDS.get(record_id, [])
	if fog.is_empty():
		return {}
	var near: Vector2 = FogData.NEAR_DISTANCES.get(record_id, Vector2.ZERO)
	return {
		"fog_near_day": near.x / 70.0, "fog_near_night": near.y / 70.0,
		"fog_day": fog[0] / 70.0, "fog_night": fog[1] / 70.0,
		"power_day": fog[2], "power_night": fog[3],
		"cap_day": fog[4], "cap_night": fog[5],
	}


## Night, dawn, noon, dusk. Each vector contains lower, upper and horizon opacity.
static func opacity_for(record_id: int, kind: StringName) -> Array:
	match record_id:
		0x0002E7AB:
			return [Vector3(0.0, 1.0, 0.0), Vector3(0.0, 1.0, 0.0), Vector3(0.0, 1.0, 0.0), Vector3(0.0, 1.0, 0.0)]
		0x000A6858:
			return [Vector3(0.69999999, 1.0, 1.0), Vector3(0.69999999, 1.0, 0.66666667), Vector3(0.69999999, 1.0, 0.91666667), Vector3(0.69999999, 1.0, 0.66666667)]
		0x0010199F:
			return [Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 0.91666667), Vector3(1.0, 1.0, 1.0)]
		0x000D299E:
			return [Vector3(1.0, 1.0, 0.69999999), Vector3(1.0, 1.0, 0.79999999), Vector3(1.0, 1.0, 0.69999999), Vector3(1.0, 1.0, 0.69999999)]
		0x000D9329:
			return [Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x0010E3D4:
			return [Vector3(0.5, 1.0, 1.0), Vector3(0.5, 1.0, 1.0), Vector3(0.40000001, 1.0, 0.91666667), Vector3(0.40000001, 1.0, 1.0)]
		0x0010C32F:
			return [Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 1.2)]
		0x000D4886:
			return [Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x0200959F:
			return [Vector3(1.0, 0.0, 0.0), Vector3(1.0, 0.0, 0.0), Vector3(1.0, 0.0, 0.0), Vector3(1.0, 0.0, 0.0)]
		0x02018DBD:
			return [Vector3(1.0, 0.0, 0.0), Vector3(1.0, 0.0, 0.0), Vector3(1.0, 0.0, 0.0), Vector3(1.0, 0.0, 0.0)]
		0x0200F89C:
			return [Vector3(0.25, 0.95, 1.0), Vector3(0.2, 0.825, 0.86666667), Vector3(0.30000001, 0.7625, 0.66666667), Vector3(0.2, 0.825, 0.66666667)]
		0x0200F89D:
			return [Vector3(0.60000002, 1.0, 1.0), Vector3(0.5, 1.0, 1.0), Vector3(0.69999999, 1.0, 0.91666667), Vector3(0.40000001, 1.0, 1.0)]
		0x02019599:
			return [Vector3(0.5, 1.0, 1.0), Vector3(0.5, 1.0, 1.0), Vector3(0.40000001, 1.0, 0.91666667), Vector3(0.40000001, 1.0, 1.0)]
		0x020195A0:
			return [Vector3(0.5, 1.0, 1.0), Vector3(0.5, 1.0, 1.0), Vector3(0.40000001, 1.0, 0.91666667), Vector3(0.40000001, 1.0, 1.0)]
		0x00105941:
			return [Vector3(0.2, 0.95, 0.0), Vector3(0.2, 0.95, 0.0), Vector3(0.2, 0.95, 0.0), Vector3(0.2, 0.95, 0.0)]
		0x00105945:
			return [Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x02006AEC:
			return [Vector3(0.40000001, 1.0, 1.0), Vector3(0.40000001, 1.0, 1.0), Vector3(0.40000001, 0.77500001, 0.73333333), Vector3(0.40000001, 1.0, 1.0)]
		0x0010D9EC:
			return [Vector3(0.40000001, 0.0, 1.0), Vector3(0.40000001, 0.0, 1.0), Vector3(0.40000001, 0.0, 1.0), Vector3(0.40000001, 0.0, 1.0)]
		0x000923FD:
			return [Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 1.0)]
		0x00105942:
			return [Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x00105943:
			return [Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x00105944:
			return [Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x04018471:
			return [Vector3(1.0, 0.8, 0.0), Vector3(0.5, 0.8125, 0.0), Vector3(1.0, 0.875, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x0401D760:
			return [Vector3(1.0, 0.875, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x04031AC0:
			return [Vector3(1.0, 0.35, 0.25), Vector3(1.0, 0.35, 0.34999999), Vector3(1.0, 0.33333333, 0.64999998), Vector3(1.0, 0.3, 0.34999999)]
		0x04032336:
			return [Vector3(1.0, 0.875, 0.0), Vector3(0.5, 0.8125, 0.0), Vector3(1.0, 0.875, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x040374B8:
			return [Vector3(0.5, 0.4, 0.0), Vector3(0.5, 0.8125, 0.0), Vector3(1.0, 0.875, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x040374B9:
			return [Vector3(1.0, 0.35, 0.25), Vector3(1.0, 0.35, 0.34999999), Vector3(1.0, 0.33333333, 0.64999998), Vector3(1.0, 0.3, 0.34999999)]
		0x040374BA:
			return [Vector3(0.5, 0.4625, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0), Vector3(1.0, 1.0, 0.0)]
		0x02010E0B:
			return [Vector3(0.5, 1.0, 1.0), Vector3(0.5, 1.0, 1.0), Vector3(0.40000001, 1.0, 0.91666667), Vector3(0.40000001, 1.0, 1.0)]
		0x02010E0E:
			return [Vector3(0.5, 1.0, 1.0), Vector3(0.5, 1.0, 1.0), Vector3(0.40000001, 1.0, 0.91666667), Vector3(0.40000001, 1.0, 1.0)]
		0x02010E0F:
			return [Vector3(0.2, 0.5, 1.0), Vector3(0.2, 0.70000001, 0.70000001), Vector3(0.30000001, 0.70625, 0.66666667), Vector3(0.2, 0.6875, 0.66666667)]
		0x02010E10:
			return [Vector3(0.2, 0.5, 1.0), Vector3(0.2, 0.70000001, 0.70000001), Vector3(0.30000001, 0.70625, 0.66666667), Vector3(0.2, 0.6875, 0.66666667)]
		0x00104AB4:
			return [Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 0.9), Vector3(1.0, 1.0, 0.91666667), Vector3(1.0, 1.0, 0.9)]
		0x00048C14:
			return [Vector3.ZERO, Vector3.ZERO, Vector3.ZERO, Vector3.ZERO]
		0x105F40:
			return [Vector3(0.0, 1.0, 1.0), Vector3(0.0, 1.0, 0.79999999), Vector3(0.0, 1.0, 0.91666667), Vector3(0.0, 1.0, 0.91666667)]
		0x02001407, 0x02014551, 0x02018DBB, 0x02018DBC:
			return [Vector3.ZERO, Vector3.ZERO, Vector3.ZERO, Vector3.ZERO]
		0x106635:
			return [Vector3(0.75, 1.0, 0.0), Vector3(0.75, 1.0, 0.0),
				Vector3(0.75, 1.0, 0.0), Vector3(0.75, 1.0, 0.0)]
		0x10FE7E:
			return [Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 1.0),
				Vector3(1.0, 1.0, 1.0), Vector3(1.0, 1.0, 0.8)]
		0x10A230, 0x10A234, 0x10A7A5, 0x10E1E4, 0x10E1E6, 0x10E1E8:
			return [
				Vector3(1.0, 0.8333, 1.0), Vector3(1.0, 0.8167, 0.8667),
				Vector3(0.7, 0.4667, 0.6667), Vector3(1.0, 0.7833, 0.8667),
			]
		0x10A240:
			return [
				Vector3(0.25, 0.8125, 0.75), Vector3(0.2, 0.825, 0.8667),
				Vector3(0.55, 0.7625, 0.6667), Vector3(0.2, 0.625, 0.6667),
			]
		0x10A242:
			return [
				Vector3(1.0, 1.0, 0.6), Vector3.ONE,
				Vector3.ONE, Vector3(1.0, 1.0, 0.8667),
			]
		0x10E1EE:
			return [
				Vector3(0.3, 0.8125, 0.75), Vector3(0.2, 0.825, 0.8667),
				Vector3(0.55, 0.7625, 0.6667), Vector3(0.2, 0.625, 0.6667),
			]
		0x10E1F2:
			return [
				Vector3(0.25, 0.7, 1.0), Vector3(0.2, 0.825, 0.8667),
				Vector3(0.3, 0.7625, 0.6667), Vector3(0.2, 0.825, 0.6667),
			]
		0x10A244, 0x10E1F0:
			return [
				Vector3(0.2, 0.5, 1.0), Vector3(0.2, 0.7, 0.7),
				Vector3(0.3, 0.7063, 0.6667), Vector3(0.2, 0.6875, 0.6667),
			]
		0x10A23B:
			return [
				Vector3(0.2, 0.95, 1.0), Vector3(0.2, 0.825, 0.8667),
				Vector3(0.5, 0.7625, 0.6667), Vector3(0.2, 0.825, 0.6667),
			]
		0x10E1EC:
			return [
				Vector3(0.25, 0.95, 1.0), Vector3(0.2, 0.825, 0.8667),
				Vector3(0.5, 0.7625, 0.6667), Vector3(0.2, 0.825, 0.6667),
			]
		0x10A237, 0x10E1EA:
			return [
				Vector3(1.0, 0.9333, 1.0), Vector3(1.0, 0.8167, 0.8667),
				Vector3(0.7, 0.4667, 0.6667), Vector3(1.0, 0.7833, 0.8667),
			]
	return Climate.LAYER_OPACITY.get(kind, [])


## The moving groups represent lower and upper sheets, narrow strips and broad horizon banks.
## Upper clear drift weights the occupied slots by their four-phase opacity.
static func drift_for(record_id: int, family_drift: Array) -> PackedVector2Array:
	var drift := PackedVector2Array(family_drift)
	match record_id:
		0x0002E7AB:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.0, 0.011220472)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.0, 0.0)
		0x000A6858:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.0, 0.0)
			drift[2] = Vector2(0.01496063, 0.0)
			drift[3] = Vector2(0.0, 0.0)
		0x0010199F:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.021456693, 0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.02519685, 0.01023622)
		0x000D299E:
			drift[0] = Vector2(0.035433071, -0.01023622)
			drift[1] = Vector2(0.017716535, -0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.035433071, -0.01023622)
		0x000D9329:
			drift[0] = Vector2(0.02992126, -0.01023622)
			drift[1] = Vector2(0.018503937, -0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034645669, -0.01023622)
		0x0010E3D4:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.026181102, 0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.02992126, 0.01023622)
		0x0010C32F:
			drift[0] = Vector2(-0.02519685, 0.01023622)
			drift[1] = Vector2(0.021456693, -0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.04015748, -0.01023622)
		0x000D4886:
			drift[0] = Vector2(0.01023622, -0.02519685)
			drift[1] = Vector2(0.019094488, -0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.035433071, -0.01023622)
		0x0200959F:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.0, 0.0)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.0, 0.0)
		0x02018DBD:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.0, 0.0)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.0, 0.0)
		0x0200F89C:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.034940945, -0.0038385827)
			drift[2] = Vector2(0.011811024, 0.0)
			drift[3] = Vector2(0.0, 0.0)
		0x0200F89D:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.026181102, 0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.02992126, 0.01023622)
		0x02019599:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.026181102, 0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.02992126, 0.01023622)
		0x020195A0:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.026181102, 0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.02992126, 0.01023622)
		0x00105941:
			drift[0] = Vector2(-0.01496063, -0.034645669)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x00105945:
			drift[0] = Vector2(-0.01023622, -0.02992126)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x02006AEC:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.011220472, 0.0)
			drift[2] = Vector2(0.0083989501, 0.0)
			drift[3] = Vector2(0.01496063, 0.0)
		0x0010D9EC:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.0, 0.0)
			drift[2] = Vector2(-0.018897638, 0.0)
			drift[3] = Vector2(0.0, 0.0)
		0x000923FD:
			drift[0] = Vector2(-0.02992126, 0.01496063)
			drift[1] = Vector2(-0.019094488, -0.0037401575)
			drift[2] = Vector2(-0.018897638, 0.0)
			drift[3] = Vector2(-0.035433071, 0.0)
		0x00105942:
			drift[0] = Vector2(-0.01023622, -0.02992126)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x00105943:
			drift[0] = Vector2(-0.01023622, -0.02992126)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x00105944:
			drift[0] = Vector2(-0.01023622, -0.02992126)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x04018471:
			drift[0] = Vector2(-0.01023622, -0.01496063)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x0401D760:
			drift[0] = Vector2(-0.01023622, -0.01496063)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x04031AC0:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.0039370079, 0.0)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.023622047, 0.0051181102)
		0x04032336:
			drift[0] = Vector2(-0.01023622, -0.01496063)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x040374B8:
			drift[0] = Vector2(-0.01023622, -0.01496063)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x040374B9:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.0039370079, 0.0)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.023622047, 0.0051181102)
		0x040374BA:
			drift[0] = Vector2(-0.01023622, -0.01496063)
			drift[1] = Vector2(0.017322835, 0.0051181102)
			drift[2] = Vector2(0.0, 0.0)
			drift[3] = Vector2(0.034908136, 0.01023622)
		0x02010E0B:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.026181102, 0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.02992126, 0.01023622)
		0x02010E0E:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.026181102, 0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.02992126, 0.01023622)
		0x02010E0F:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.034940945, -0.0038385827)
			drift[2] = Vector2(0.011811024, 0.0)
			drift[3] = Vector2(0.0, 0.0)
		0x02010E10:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.034940945, -0.0038385827)
			drift[2] = Vector2(0.011811024, 0.0)
			drift[3] = Vector2(0.0, 0.0)
		0x00104AB4:
			drift[0] = Vector2(0.02519685, 0.0)
			drift[1] = Vector2(0.021456693, 0.0051181102)
			drift[2] = Vector2(0.02519685, 0.0)
			drift[3] = Vector2(0.02519685, 0.01023622)
		0x00048C14:
			drift.fill(Vector2.ZERO)
		0x105F40:
			drift[0] = Vector2(0.0, 0.0)
			drift[1] = Vector2(0.01023622, -0.01023622)
			drift[2] = Vector2(-0.0070866142, 0.0)
			drift[3] = Vector2(0.02519685, 0.01023622)
		0x02001407, 0x02014551, 0x02018DBB, 0x02018DBC:
			drift.fill(Vector2.ZERO)
		0x106635:
			drift[0] = Vector2(-0.010236, -0.034646)
			drift[1] = Vector2(-0.035433, -0.010236)
			drift[2] = Vector2(0.000000, 0.000000)
			drift[3] = Vector2(0.034908, 0.010236)
		0x10FE7E:
			drift[0] = Vector2(-0.029921, 0.010236)
			drift[1] = Vector2(-0.025197, 0.010236)
			drift[2] = Vector2(0.025197, 0.000000)
			drift[3] = Vector2(0.029921, 0.010236)
		0x10A230, 0x10A234, 0x10A7A5, 0x10E1E4, 0x10E1E6, 0x10E1E8:
			drift[0] = Vector2(0.010236, 0.000000)
			drift[1] = Vector2(0.036180, -0.002824)
		0x10A240, 0x10E1EE:
			drift[1] = Vector2(0.035414, -0.003638)
		0x10E1F2:
			drift[0] = Vector2(0.032283, -0.010236)
			drift[1] = Vector2(0.033182, -0.002754)
		0x10A244, 0x10E1F0:
			drift[1] = Vector2(0.035418, -0.003009)
		0x10A237, 0x10E1EA:
			drift[0] = Vector2(0.010236, 0.000000)
			drift[1] = Vector2(0.036050, -0.003071)
	return drift
