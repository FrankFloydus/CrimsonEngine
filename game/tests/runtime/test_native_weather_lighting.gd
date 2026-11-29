extends RefCounted

const Weather := preload("res://world/environment/weather/weather.gd")
const Variants := preload("res://world/environment/weather/regional_variants.gd")
const OpticsBlend := preload("res://world/environment/weather/optics_blend.gd")
const NativeGrade := preload("res://world/environment/weather/native_weather_grade.gd")
const WeatherSky := preload("res://world/environment/weather/northern_sky.tres")

const OPTICAL_TRACKS := ["graded_key", "ambient", "ambient_x_neg", "ambient_z_pos", "graded_fog_near", "graded_fog_far"]
const TEST_PHASES := [Vector3(0, 1, 0.25), Vector3(1, 2, 0.9), Vector3(2, 3, 0.25), Vector3(3, 0, 0.9)]


func run(tests) -> void:
	_test_environment_resources(tests)
	_test_projectors(tests)
	_test_optical_transitions(tests)
	_test_weather_outputs(tests)


func _test_environment_resources(tests) -> void:
	for mode: Environment.FogMode in [Environment.FOG_MODE_EXPONENTIAL, Environment.FOG_MODE_DEPTH, Environment.FOG_MODE_OUTDOOR, Environment.FOG_MODE_OUTDOOR_AXIAL]:
		for integrated: bool in [false, true]:
			tests.run_case("environment / fog mode %d with integrated height %s" % [mode, integrated], func() -> void:
				var env := Environment.new()
				env.fog_enabled = true
				env.fog_mode = mode
				env.fog_height_integrated = integrated
				env.fog_height_falloff = 0.017
				env.fog_start_distance = 100.0
				env.fog_depth_begin = 35.0
				env.fog_depth_end = 800.0
				env.fog_far_color = Color(0.51, 0.62, 0.83)
				env.outdoor_fog_framebuffer_range = 1.6
				var copy := env.duplicate() as Environment
				tests.check(copy.fog_enabled and copy.fog_mode == mode and copy.fog_height_integrated == integrated, "Changing fog modes keeps integrated height settings available on resource copies")
				tests.check(is_equal_approx(copy.fog_height_falloff, 0.017) and is_equal_approx(copy.fog_start_distance, 100.0), "Integrated fog keeps its start distance and falloff")
				tests.check(is_equal_approx(copy.fog_depth_begin, 35.0) and is_equal_approx(copy.fog_depth_end, 800.0), "Depth-based fog keeps its distance range")
				tests.check(copy.fog_far_color.is_equal_approx(env.fog_far_color) and is_equal_approx(copy.outdoor_fog_framebuffer_range, 1.6), "Outdoor fog keeps its color and HDR framebuffer range")
			)
	tests.run_case("environment / fog range limits", func() -> void:
		var env := Environment.new()
		env.fog_height_integrated = true
		env.fog_height_falloff = -0.05
		env.fog_start_distance = -2.0
		env.outdoor_fog_framebuffer_range = 0.25
		tests.check(is_zero_approx(env.fog_height_falloff) and is_zero_approx(env.fog_start_distance), "Integrated fog clamps negative falloff and distance")
		tests.check(is_equal_approx(env.outdoor_fog_framebuffer_range, 1.0), "Outdoor fog cannot narrow the framebuffer range below one")
	)
	for sample: Vector2 in [Vector2(-1, -1), Vector2(0.75, 0.2), Vector2(4, 1), Vector2(10, 3)]:
		for world_space: bool in [false, true]:
			tests.run_case("environment / SDFGI refinements %s with world space %s" % [sample, world_space], func() -> void:
				var env := Environment.new()
				env.sdfgi_contact_refinement_radius = sample.x
				env.sdfgi_contact_refinement_strength = sample.y
				env.sdfgi_world_space_irradiance = world_space
				var copy := env.duplicate() as Environment
				tests.check(is_equal_approx(copy.sdfgi_contact_refinement_radius, clampf(sample.x, 0.0, 4.0)), "Contact refinement preserves the supported radius")
				tests.check(is_equal_approx(copy.sdfgi_contact_refinement_strength, clampf(sample.y, 0.0, 1.0)), "Contact refinement preserves the supported strength")
				tests.check(copy.sdfgi_world_space_irradiance == world_space, "Irradiance space is independently configurable")
			)
	tests.run_case("environment / ordered directional fill and scalar ambient", func() -> void:
		var env := Environment.new()
		var lobes := PackedColorArray([Color.RED, Color.GREEN, Color.BLUE, Color.CYAN, Color.MAGENTA, Color(1.5, 1.2, 0.8)])
		env.ambient_light_directional_colors = lobes
		env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
		env.ambient_light_color = Color(0.44, 0.52, 0.68)
		env.ambient_light_energy = 0.82
		env.ambient_light_sky_contribution = 0.36
		var copy := env.duplicate() as Environment
		tests.check(copy.ambient_light_directional_colors == lobes, "All six ambient lobes preserve order and HDR color")
		tests.check(copy.ambient_light_color.is_equal_approx(env.ambient_light_color) and is_equal_approx(copy.ambient_light_energy, 0.82), "The scalar ambient term is independent of the lobes")
		copy.ambient_light_directional_colors = PackedColorArray()
		tests.check(copy.ambient_light_directional_colors.is_empty() and env.ambient_light_directional_colors == lobes, "A copied environment can clear directional fill without mutating the source")
	)
	tests.run_case("environment / weather grade avoids a second tone map and camera exposure", func() -> void:
		var env := Environment.new()
		var camera := CameraAttributesPractical.new()
		env.tonemap_mode = Environment.TONE_MAPPER_AGX
		env.tonemap_exposure = 2.0
		env.glow_enabled = true
		env.adjustment_enabled = true
		camera.auto_exposure_enabled = true
		NativeGrade.prepare_environment(env, camera)
		tests.check(env.tonemap_mode == Environment.TONE_MAPPER_LINEAR and is_equal_approx(env.tonemap_exposure, 1.0), "A natively graded frame uses a unity linear final blit")
		tests.check(not env.glow_enabled and not env.adjustment_enabled and not camera.auto_exposure_enabled, "Native grading supplies exposure, bloom and color correction without built-in duplication")
	)


func _test_projectors(tests) -> void:
	var projected := GradientTexture2D.new()
	projected.gradient = Gradient.new()
	for mode: DirectionalLight3D.SkyMode in [DirectionalLight3D.SKY_MODE_LIGHT_AND_SKY, DirectionalLight3D.SKY_MODE_LIGHT_ONLY, DirectionalLight3D.SKY_MODE_SKY_ONLY]:
		for size: float in [0.0, 1.75, 64.0, 9300.0]:
			tests.run_case("directional light / sky mode %d with %s m projector" % [mode, size], func() -> void:
				var sun := DirectionalLight3D.new()
				sun.sky_mode = mode
				sun.light_energy = 2.25
				sun.light_projector = projected
				sun.directional_projector_size = size
				tests.check(is_equal_approx(sun.get_param(Light3D.PARAM_DIRECTIONAL_PROJECTOR_SIZE), size), "The scene property reaches the native directional projector slot")
				sun.set_param(Light3D.PARAM_DIRECTIONAL_PROJECTOR_SIZE, size + 0.5)
				var scene := PackedScene.new()
				var packed := scene.pack(sun) == OK
				sun.free()
				if not packed:
					tests.check(false, "Pack the authored directional light")
					return
				var loaded := scene.instantiate() as DirectionalLight3D
				tests.check(loaded != null, "Load the authored directional light")
				if loaded == null:
					return
				tests.check(is_equal_approx(loaded.directional_projector_size, size + 0.5) and loaded.light_projector == projected, "Projector size and texture survive scene packing")
				tests.check(loaded.sky_mode == mode and is_equal_approx(loaded.light_energy, 2.25), "Projector edits preserve sky participation and direct light energy")
				loaded.free()
			)


func _test_optical_transitions(tests) -> void:
	var clear := Variants.record_for(&"pine_forest", &"clear", false)
	var rain := Variants.record_for(&"pine_forest", &"rain", false)
	var snow := Variants.record_for(&"snow_country", &"snow", false)
	for phase: Vector3 in TEST_PHASES:
		for progress: float in [0.0, 0.25, 0.5, 0.875, 1.0]:
			tests.run_case("optics / interrupted rain at %.3f across time keys %s" % [progress, phase], func() -> void:
				var optics := OpticsBlend.new()
				optics.transition_to(clear, &"clear", 1.0)
				optics.transition_to(rain, &"rain", 1.0)
				var displayed := optics.sample(int(phase.x), int(phase.y), phase.z, progress)
				optics.transition_to(snow, &"snow", progress)
				var next_start := optics.sample(int(phase.x), int(phase.y), phase.z, 0.0)
				var next_end := optics.sample(int(phase.x), int(phase.y), phase.z, 1.0)
				var next_middle := optics.sample(int(phase.x), int(phase.y), phase.z, 0.5)
				for track: String in OPTICAL_TRACKS:
					var expected: Color = displayed[track]
					tests.check(expected.is_equal_approx(next_start[track]), "%s keeps the visible color when the forecast changes mid-blend" % track)
					var outgoing_delta: float = expected.get_luminance()
					var incoming_delta: float = next_end[track].get_luminance()
					var blended: float = next_middle[track].get_luminance()
					tests.check(blended >= minf(outgoing_delta, incoming_delta) - 0.002 and blended <= maxf(outgoing_delta, incoming_delta) + 0.002, "%s blends within the two endpoint luminances" % track)
			)


func _test_weather_outputs(tests) -> void:
	var stage := Node3D.new()
	var world := WorldEnvironment.new()
	world.name = "WorldEnvironment"
	var authored := Environment.new()
	authored.background_mode = Environment.BG_COLOR
	authored.ambient_light_color = Color.MAGENTA
	authored.sky = Sky.new()
	authored.sky.sky_material = PhysicalSkyMaterial.new()
	world.environment = authored
	stage.add_child(world)
	var sunlight := DirectionalLight3D.new()
	sunlight.name = "DirectionalLight3D"
	stage.add_child(sunlight)
	var player := Camera3D.new()
	player.name = "PlayerCharacter"
	player.current = true
	stage.add_child(player)
	var weather := Weather.new()
	weather.weather_environment = world
	weather.weather_sun = sunlight
	weather.weather_player = player
	weather.forecast_seed = 2018
	weather.starting_weather = "clear"
	weather.time_scale = 0.0
	stage.add_child(weather)
	tests.root.add_child(stage)
	weather.set_process(false)
	var rendered := world.environment
	var moon := weather.get_node_or_null("Moonlight") as DirectionalLight3D
	tests.run_case("weather lighting / separate authored and live resources", func() -> void:
		tests.check(rendered != authored and rendered.sky != authored.sky, "Live weather edits a local environment and sky resource")
		tests.check(authored.ambient_light_color == Color.MAGENTA and authored.background_mode == Environment.BG_COLOR, "Weather startup preserves author-selected values in the source resource")
		var sky := rendered.sky.sky_material as ShaderMaterial
		tests.check(sky != null and sky != WeatherSky and sky.shader == WeatherSky.shader, "A stock sky uses an independent copy of the built-in weather material")
		tests.check(rendered.background_mode == Environment.BG_SKY and rendered.ambient_light_source == Environment.AMBIENT_SOURCE_COLOR, "Weather supplies the sky and an independent ambient color")
		tests.check(rendered.fog_enabled and rendered.fog_mode == Environment.FOG_MODE_OUTDOOR_AXIAL, "The weather controller uses the native axial outdoor fog path")
	)
	for kind: StringName in [&"clear", &"cloudy", &"fog", &"rain", &"thunderstorm", &"snow", &"blizzard"]:
		for hour: float in [0.0, 7.5, 12.0, 18.5]:
			tests.run_case("weather lighting / %s at %.1f" % [kind, hour], func() -> void:
				weather.set_weather(kind, 0.0)
				weather.set_time_of_day(hour)
				var lobes := rendered.ambient_light_directional_colors
				tests.check(lobes.size() == 6, "All six directional ambient faces are sent to the Environment")
				for lobe: Color in lobes:
					tests.check(is_finite(lobe.r) and is_finite(lobe.g) and is_finite(lobe.b) and minf(minf(lobe.r, lobe.g), lobe.b) >= 0.0, "Ambient face radiance is finite and nonnegative")
				tests.check(rendered.ambient_light_energy > 0.0 and is_zero_approx(rendered.ambient_light_sky_contribution), "Lighting uses authored ambient rather than double-counting the sky irradiance")
				tests.check(rendered.fog_depth_begin >= 0.0 and rendered.fog_depth_end > rendered.fog_depth_begin and rendered.fog_density >= 0.0 and rendered.fog_density <= 1.0, "Weather supplies an ordered depth interval and normalized fog cap")
				tests.check(moon != null and sunlight.sky_mode == DirectionalLight3D.SKY_MODE_LIGHT_ONLY and moon.sky_mode == DirectionalLight3D.SKY_MODE_LIGHT_ONLY, "Directional sun and moon light the scene independently of the authored sky discs")
				tests.check(is_finite(sunlight.light_energy) and sunlight.light_energy >= 0.0 and sunlight.visible == (sunlight.light_energy > 0.001), "Sun intensity and visibility agree")
			)
	tests.run_case("weather lighting / clear noon sun and midnight", func() -> void:
		weather.set_weather(&"clear", 0.0)
		weather.set_time_of_day(0.0)
		var night := sunlight.light_energy
		weather.set_time_of_day(12.0)
		tests.check(sunlight.visible and sunlight.light_energy > night + 0.1, "Clear noon has a visible direct sun and visibly greater intensity than midnight")
		tests.check(sunlight.global_basis.z.y > 0.1, "The noon light aims down from above the horizon")
	)
	tests.run_case("weather wind / gusts animate a paused clear day", func() -> void:
		weather.clear_wind_speed = Vector2(2.0, 14.0)
		weather.set_weather(&"clear", 0.0)
		var initial: Vector2 = weather.get_weather_state().wind
		var varied_speed := false
		var varied_direction := false
		for step in 12:
			weather.call("_process", 5.0)
			var state := weather.get_weather_state()
			var wind: Vector2 = state.wind
			var speed := wind.length()
			tests.check(speed >= 1.999 and speed <= 14.001, "Live gusts stay within the clear-weather wind range")
			tests.check(state.target == &"clear" and is_equal_approx(state.hour, 12.0), "A gust changes neither weather nor paused time of day")
			varied_speed = varied_speed or absf(speed - initial.length()) > 0.15
			varied_direction = varied_direction or absf(wind.angle_to(initial)) > 0.05
		tests.check(varied_speed and varied_direction, "Deterministic clear-weather gusts vary in speed and direction")
	)
	stage.free()
