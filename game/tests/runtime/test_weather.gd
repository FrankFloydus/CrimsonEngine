extends RefCounted

const Weather := preload("res://world/environment/weather/weather.gd")
const Climate := preload("res://world/environment/weather/exterior_climate.gd")
const Region := preload("res://world/environment/weather/weather_region.gd")
const Variants := preload("res://world/environment/weather/regional_variants.gd")

const CLOCK_SAMPLES := [0.0, 5.0, 6.25, 7.5, 10.0, 12.0, 16.0, 18.5, 21.0, 23.99]
const RANGE_FIELDS := [&"transition", &"rain", &"snow", &"low_cover", &"mist", &"night", &"aurora", &"water_ripple"]


func run(tests) -> void:
	# The terrain water levels straddle the coast cutoff for the same player position.
	var layouts := [
		{"label": "legacy terrain name", "streaming": true, "terrain": "Terrain", "water_level": -5.0, "region": &"pine_forest"},
		{"label": "renamed terrain", "streaming": true, "terrain": "CrimsonTerrain", "water_level": 1.0, "region": &"coast"},
		{"label": "streaming without terrain", "streaming": true, "terrain": "", "water_level": 0.0, "region": &"pine_forest"},
		{"label": "standalone outdoors", "streaming": false, "terrain": "", "water_level": 0.0, "region": &""},
	]
	for layout: Dictionary in layouts:
		_run_layout(tests, layout)
	_test_climate(tests)


func _run_layout(tests, layout: Dictionary) -> void:
	var label := "weather / %s" % layout.label
	var stage := _make_layout(layout)
	var weather := stage.get_node("Weather") as Weather
	var player := weather.weather_player as Camera3D
	tests.begin_case(label + " / regional startup")
	tests.root.add_child(stage)
	weather.set_process(false)
	var initial := weather.get_weather_state()
	var ready: bool = initial.get("record_id", 0) > 0
	tests.check(ready, "The controller starts with a valid weather record")
	if ready:
		tests.check(initial.region == layout.region, "Expected region %s, got %s" % [layout.region, initial.region])
		tests.check(initial.automatic and is_equal_approx(initial.transition, 1.0), "Regional startup settles immediately in automatic mode")
		tests.check(weather.has_node("TerrainClouds") and weather.has_node("Precipitation"), "The atmosphere and particle children are initialized")
	tests.end_case()
	if not ready:
		stage.free()
		return

	for kind: StringName in Weather.PREVIEW:
		for hour: float in CLOCK_SAMPLES:
			tests.run_case("%s / %s at %05.2f" % [label, kind, hour], func() -> void:
				weather.set_weather(kind, 0.0)
				weather.set_calendar_time(0, hour)
				weather.call("_process", 0.2)
				var state := weather.get_weather_state()
				_check_state(tests, state)
				tests.check(state.target == StringName(String(kind).trim_suffix("_aurora")), "The selected profile is active")
				tests.check(is_equal_approx(state.hour, hour) and state.day == 0, "A runtime tick preserves a paused clock")
				tests.check(state.record_id > 0 and not state.automatic, "Manual selection uses a valid weather record")
				tests.check(is_equal_approx(state.transition, 1.0), "Instant selection fully settles the transition")
				var aurora := 1.0 if String(kind).ends_with("_aurora") else 0.0
				tests.check(is_equal_approx(state.aurora, aurora), "The profile applies its authored aurora state")
				if hour == 0.0 or hour == 12.0:
					tests.check((state.night > 0.5) == (hour == 0.0), "Midnight and noon have distinct lighting states")
			)

	_test_calendar(tests, weather, label)
	_test_transitions(tests, weather, label)
	_test_wind(tests, weather, label)
	_test_regions(tests, weather, player, label)
	stage.free()


func _make_layout(layout: Dictionary) -> Node3D:
	var stage := Node3D.new()
	stage.name = "WeatherFixture"
	var weather := Weather.new()
	var environment := WorldEnvironment.new()
	environment.name = "OutdoorEnvironment"
	environment.environment = Environment.new()
	stage.add_child(environment)
	var sun := DirectionalLight3D.new()
	sun.name = "SunKeyLight"
	stage.add_child(sun)
	if layout.streaming:
		var streaming := StreamingWorld.new()
		streaming.name = "OutdoorTiles"
		streaming.process_mode = Node.PROCESS_MODE_DISABLED
		weather.weather_streaming_world = streaming
		if not layout.terrain.is_empty():
			var terrain := CrimsonTerrain.new()
			terrain.name = layout.terrain
			terrain.water_level = layout.water_level
			streaming.add_child(terrain)
			weather.weather_terrain = terrain
		stage.add_child(streaming)
	var player := Camera3D.new()
	player.name = "OutdoorCamera"
	player.current = true
	player.position = Vector3(128.0, 4.0, 128.0)
	stage.add_child(player)
	weather.name = "Weather"
	weather.weather_environment = environment
	weather.weather_sun = sun
	weather.weather_player = player
	weather.forecast_seed = 1907
	weather.time_scale = 0.0
	weather.preview_keys = false
	stage.add_child(weather)
	return stage


func _check_state(tests, state: Dictionary) -> void:
	for field: StringName in RANGE_FIELDS:
		var value: float = state.get(field, NAN)
		tests.check(is_finite(value) and value >= -0.0001 and value <= 1.0001, "%s is normalized, got %s" % [field, value])
	var wind: Vector2 = state.get("wind", Vector2(INF, INF))
	tests.check(wind.is_finite() and wind.length() >= 1.499 and wind.length() <= 24.001, "Automatic wind includes a breeze and stays within configured bounds")


func _test_calendar(tests, weather: Weather, label: String) -> void:
	tests.run_case(label + " / initial calendar", func() -> void:
		weather.set_calendar_time(0, 0.0)
		var date := weather.get_calendar_time()
		tests.check(date.year == 201 and date.month == 8 and date.day_of_month == 17, "Day zero is August 17, 201")
	)
	tests.run_case(label + " / calendar rollover", func() -> void:
		weather.set_calendar_time(136, 23.75)
		weather.advance_world_time(0.5)
		var date := weather.get_calendar_time()
		tests.check(date.year == 202 and date.month == 1 and date.day_of_month == 1, "Clock advances into the next calendar year")
		tests.check(is_equal_approx(date.hour, 0.25), "Clock preserves the fraction after midnight")
	)
	tests.run_case(label + " / calendar seek and invalid time", func() -> void:
		weather.set_calendar_time(0, -0.25)
		var state := weather.get_weather_state()
		tests.check(state.day == -1 and is_equal_approx(state.hour, 23.75), "A negative seek lands on the previous day")
		weather.set_time_of_day(25.0)
		weather.set_calendar_time(5, NAN)
		weather.advance_world_time(INF)
		weather.advance_world_time(-2.0)
		state = weather.get_weather_state()
		tests.check(state.day == -1 and is_equal_approx(state.hour, 1.0), "Hour-only seek wraps within the day and invalid advances are ignored")
	)


func _test_transitions(tests, weather: Weather, label: String) -> void:
	tests.run_case(label + " / real-time weather transition", func() -> void:
		weather.set_weather(&"clear", 0.0)
		weather.set_weather(&"rain", 2.0)
		var state := weather.get_weather_state()
		tests.check(state.target == &"rain" and is_equal_approx(state.transition_duration, 2.0), "Rain uses the requested two-second transition")
		weather.call("_process", 0.5)
		state = weather.get_weather_state()
		tests.check(is_equal_approx(state.transition, 0.25), "The blend advances by elapsed real seconds with the world clock paused")
		weather.call("_process", 1.5)
		state = weather.get_weather_state()
		tests.check(is_equal_approx(state.transition, 1.0), "The blend settles and does not overshoot")
	)
	tests.run_case(label + " / exact record override", func() -> void:
		var record := Variants.record_for(&"pine_forest", &"clear", false)
		tests.check(record > 0 and weather.set_weather_record(record, 0.0), "A valid installed weather record is accepted")
		tests.check(not weather.set_weather_record(-1, 0.0), "An unknown record is rejected")
		tests.check(not weather.set_weather_record(record, INF), "An invalid transition duration is rejected")
		tests.check(weather.get_weather_state().record_id == record, "Rejected changes preserve the active record")
	)
	tests.run_case(label + " / immediate gameplay request and resume", func() -> void:
		weather.resume_climate()
		weather.request_weather(&"snow", true)
		var state := weather.get_weather_state()
		tests.check(state.automatic and state.requested_override and state.pending_override == &"", "A gameplay request overrides but retains automatic forecasting")
		tests.check(state.target == &"snow" and is_equal_approx(state.transition, 1.0), "An immediate request settles in the requested weather")
		weather.resume_climate()
		state = weather.get_weather_state()
		tests.check(state.automatic and not state.requested_override, "Resuming clears gameplay overrides")
	)


func _test_wind(tests, weather: Weather, label: String) -> void:
	tests.run_case(label + " / configured clear wind", func() -> void:
		weather.clear_wind_speed = Vector2(7.0, 7.0)
		weather.set_weather(&"clear", 0.0)
		var state := weather.get_weather_state()
		tests.check(is_equal_approx(state.wind.length(), 7.0), "Clear weather honors its own authored wind range")
		weather.clear_wind_speed = Vector2(1.5, 12.0)
	)
	var bearings := [Vector2(0.0, -1.0), Vector2(1.0, 0.0), Vector2(0.0, 1.0), Vector2(-1.0, 0.0)]
	for direction: int in range(bearings.size()):
		tests.run_case("%s / wind travels at %d degrees" % [label, direction * 90], func() -> void:
			weather.wind_override_enabled = true
			weather.wind_override_speed = 6.0
			weather.wind_override_bearing = direction * 90.0
			weather.set_time_of_day(12.0)
			var wind: Vector2 = weather.get_weather_state().wind
			tests.check(wind.distance_to(bearings[direction] * 6.0) < 0.0001, "An override travels clockwise from north at the requested speed")
		)
	weather.wind_override_enabled = false


func _test_regions(tests, weather: Weather, player: Camera3D, label: String) -> void:
	var climate := Climate.new()
	climate.use_streaming_landmarks = false
	var fallback := Variants.record_for(&"pine_forest", &"cloudy", false)
	climate.fallback_record_choices = [Vector2i(fallback, 1)]
	var regular := _make_area("mountains", 20, false)
	var override := _make_area("snow_country", 1, true)
	var high_override := _make_area("coast", 2, true)
	var areas: Array[Region] = [null, regular, override, high_override]
	weather.set_weather(&"clear", 0.0)
	tests.run_case(label + " / overlapping region areas", func() -> void:
		weather.set_exterior_climate(climate, areas)
		tests.check(weather.get_weather_state().region == &"coast", "Override tier wins before priority, then highest priority wins within the tier")
	)
	tests.run_case(label + " / explicit region", func() -> void:
		weather.climate_region = "pine_forest"
		weather.set_exterior_climate(climate, areas)
		tests.check(weather.get_weather_state().region == &"pine_forest", "An explicit region bypasses overlapping area geometry")
		weather.climate_region = "automatic"
	)
	tests.run_case(label + " / altitude filter", func() -> void:
		override.altitude = Vector2(5.0, 10.0)
		high_override.altitude = Vector2(-10.0, 3.0)
		weather.set_exterior_climate(climate, areas)
		tests.check(weather.get_weather_state().region == &"mountains", "Out-of-range override areas yield to a containing regular area")
	)
	tests.run_case(label + " / exits into exact fallback forecast", func() -> void:
		player.position.x = 400.0
		weather.call("_process", 1.01)
		tests.check(weather.get_weather_state().region == &"", "Leaving all authored areas clears the previous region")
		weather.resume_climate()
		var state := weather.get_weather_state()
		tests.check(fallback > 0 and state.record_id == fallback and state.target == &"cloudy", "A one-entry fallback deterministically picks the configured record")
	)


func _make_area(region: String, priority: int, is_override: bool) -> Region:
	var area := Region.new()
	area.region = region
	area.priority = priority
	area.override_weather = is_override
	area.boundary = PackedVector2Array([Vector2(100.0, 100.0), Vector2(160.0, 100.0), Vector2(160.0, 160.0), Vector2(100.0, 160.0)])
	return area


func _test_climate(tests) -> void:
	for region: StringName in Variants.region_keys():
		tests.run_case("weather / forecast table / %s" % region, func() -> void:
			var forecast := Variants.forecast_for(region)
			var total := 0
			for entry: Array in forecast:
				var record_type := Variants.weather_type(entry[0])
				tests.check(record_type == [entry[2], entry[3]], "Record %s resolves to its catalogued weather kind and aurora flag" % entry[0])
				tests.check(entry[1] >= 0, "Record %s has a nonnegative forecast weight" % entry[0])
				total += int(entry[1])
			tests.check(total > 0, "The installed region has selectable weather")
		)
	tests.run_case("weather / invalid fallback entries are discarded", func() -> void:
		var record := Variants.record_for(&"pine_forest", &"clear", false)
		var choices: Array[Vector2i] = [Vector2i(-1, 5), Vector2i(record, 0), Vector2i(record, -2), Vector2i(record, 3)]
		var forecast := Variants.forecast_choices(choices)
		tests.check(forecast.size() == 1 and forecast[0][0] == record and forecast[0][1] == 3, "Only positive weights for known weather records enter the fallback forecast")
	)
	tests.run_case("weather / volatility bounds", func() -> void:
		var climate := Climate.new()
		climate.volatility = -1
		tests.check(is_equal_approx(climate.weather_interval(), 23.0), "Volatility below the range uses the 23-hour interval")
		climate.volatility = 128
		tests.check(climate.weather_interval() > 11.0 and climate.weather_interval() < 13.0, "Intermediate volatility produces an intermediate interval")
		climate.volatility = 256
		tests.check(is_equal_approx(climate.weather_interval(), 1.0), "Volatility above the range uses the one-hour interval")
	)
