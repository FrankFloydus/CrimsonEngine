@tool
extends Node3D

const METRES_PER_UNIT := 1.0 / 70.0
const EMBERS := 0
const SNOW := 1
const EMIT_FLAGS := GPUParticles3D.EMIT_FLAG_POSITION | GPUParticles3D.EMIT_FLAG_ROTATION_SCALE \
		| GPUParticles3D.EMIT_FLAG_VELOCITY | GPUParticles3D.EMIT_FLAG_CUSTOM

# Both NiParticleSystems birth at the camera, then advance in world space.
const SOURCE := [
	{"center": Vector3(0, 12.458984, -261.270111), "box": Vector3(540.521179, 689.920044, 415),
		"speed": 60.0, "speed_variation": 36.0, "radius": 2.5, "radius_variation": 1.5,
		"life": 3.3333335, "life_variation": 0.0, "spin": 40.0, "spin_variation": 30.0,
		"gravity_pitch_offset": 0.0},
	{"center": Vector3(-10.698242, -164.813965, -267.420837), "box": Vector3(752.767883, 314.548889, 682.359314),
		"speed": 90.0, "speed_variation": 18.0, "radius": 2.0, "radius_variation": 1.0,
		"life": 3.3333335, "life_variation": 0.83333335, "spin": 120.0, "spin_variation": 30.0,
		"gravity_pitch_offset": -0.63793},
]

# NiFloatData keys store incoming and outgoing cubic tangents.
const EMBER_RATE := [
	Vector4(0.0, 30.0, 0.0, 0.0), Vector4(3.9, 30.0, 0.0, -0.2751),
	Vector4(4.1, 21.7480, -0.2751, 0.0), Vector4(9.066667, 21.7480, 0.0, 0.2751),
	Vector4(9.733333, 30.0, 0.2751, 0.0), Vector4(16.333333, 30.0, 0.0, -0.4634),
	Vector4(16.533333, 16.0992, -0.4634, 0.0), Vector4(18.5, 16.0992, 0.0, 0.4634),
	Vector4(19.5, 30.0, 0.4634, 0.0), Vector4(27.566667, 30.0, 0.0, -0.3504),
	Vector4(27.766667, 19.4884, -0.3504, 0.0), Vector4(36.933334, 19.4884, 0.0, 0.0),
]
const GRAVITY_STRENGTH := [
	Vector4(2.333333, 225.0, 0.0, 0.0), Vector4(2.633333, 228.1046, 0.0, 0.0),
	Vector4(2.766667, 222.2545, -0.0031, -0.0055), Vector4(3.0, 220.3847, 0.0, 0.0),
	Vector4(3.4, 225.0, 0.0, 0.0),
]
const GRAVITY_PITCH := [
	Vector4(2.333333, -1.21963, 0.0, 0.0), Vector4(2.633333, -1.24665, -0.07542, -0.08380),
	Vector4(2.966667, -1.56209, 0.0, 0.0), Vector4(3.233333, -1.02849, 0.0, 0.0),
	Vector4(3.4, -1.21963, 0.0, 0.0),
]
const GRAVITY_YAW := [
	Vector4(2.333333, -3.15956, 0.0, 0.0), Vector4(2.633333, -2.91966, 0.0, 0.0),
	Vector4(2.966667, -3.30008, 0.0, 0.0), Vector4(3.233333, -3.30008, 0.0, 0.0),
	Vector4(3.4, -3.15956, 0.0, 0.0),
]

@onready var _systems: Array[GPUParticles3D] = [$Embers, $Snow]

var _camera: Camera3D
var _active := false
var _elapsed := 0.0
var _credits := Vector2.ZERO
var _death_times: Array[PackedFloat64Array] = [PackedFloat64Array(), PackedFloat64Array()]
var _random := RandomNumberGenerator.new()
var _draw_available := false


func _ready() -> void:
	_draw_available = DisplayServer.get_name() != "headless" and RenderingServer.get_current_rendering_method() != "gl_compatibility"
	hide()
	set_process(false)


func set_weather_active(active: bool, camera: Camera3D) -> void:
	var camera_changed := camera != _camera
	_camera = camera
	active = active and is_instance_valid(_camera)
	if active and camera_changed:
		for emitter in _systems:
			(emitter.material_override as ShaderMaterial).set_shader_parameter(&"camera_near", camera.near)
	if active == _active:
		return
	_active = active
	visible = active
	set_process(active)
	if active:
		_elapsed = 0.0
		_credits = Vector2.ZERO
		global_transform = camera.get_camera_transform()
		for field in _systems.size():
			_death_times[field].clear()
			if _draw_available:
				_systems[field].restart()
				_systems[field].emitting = false


func _process(delta: float) -> void:
	if not is_instance_valid(_camera):
		set_weather_active(false, null)
		return
	global_transform = _camera.get_camera_transform()
	_elapsed += delta
	var ember_phase := fposmod(_elapsed + 19.330423, 36.933334)
	var ember_births := _sample(EMBER_RATE, ember_phase) if ember_phase < 33.333332 else 0.0
	_advance_field(EMBERS, ember_births, delta)
	_advance_field(SNOW, 30.0, delta)


func _advance_field(field: int, rate: float, delta: float) -> void:
	var emitter := _systems[field]
	var profile: Dictionary = SOURCE[field]
	var motion := emitter.process_material as ShaderMaterial
	# The World Aligned force uses the last row of the source ZYX matrix in world space.
	var pitch := _sample(GRAVITY_PITCH, _elapsed) + float(profile.gravity_pitch_offset)
	var yaw := _sample(GRAVITY_YAW, _elapsed)
	var gravity := Vector3(-sin(yaw), cos(yaw) * cos(pitch), -cos(yaw) * sin(pitch))
	var acceleration := gravity * _sample(GRAVITY_STRENGTH, _elapsed) * 1.6 * METRES_PER_UNIT
	motion.set_shader_parameter(&"acceleration", acceleration)
	if field == SNOW:
		var box_forward := lerpf(311.269775, 266.395020, smoothstep(0.0, 2.6, _elapsed))
		motion.set_shader_parameter(&"recycle_minimum", Vector3(-391.05, -332.99, -box_forward - 250.0) * METRES_PER_UNIT)
	var active_lives := PackedFloat64Array()
	for deadline in _death_times[field]:
		if deadline > _elapsed:
			active_lives.append(deadline)
	_credits[field] += rate * delta
	var births := floori(_credits[field])
	_credits[field] -= births
	for i in mini(births, emitter.amount - active_lives.size()):
		var life: float = profile.life + _random.randf_range(-profile.life_variation, profile.life_variation)
		active_lives.append(_elapsed + life)
		if _draw_available:
			_birth(emitter, profile, life)
	_death_times[field] = active_lives


func _birth(emitter: GPUParticles3D, profile: Dictionary, life: float) -> void:
	var cube := Vector3(_random.randf(), _random.randf(), _random.randf()) - Vector3.ONE * 0.5
	var point: Vector3 = (profile.center + profile.box * cube) * METRES_PER_UNIT
	var speed: float = profile.speed + _random.randf_range(-profile.speed_variation, profile.speed_variation)
	var inclination := _random.randf_range(-PI, PI)
	var azimuth := _random.randf_range(-TAU, TAU)
	var direction := Vector3(sin(inclination) * cos(azimuth), cos(inclination), -sin(inclination) * sin(azimuth))
	var size: float = (profile.radius + _random.randf_range(-profile.radius_variation, profile.radius_variation)) * METRES_PER_UNIT
	var spin: float = profile.spin + _random.randf_range(-profile.spin_variation, profile.spin_variation)
	spin = deg_to_rad(spin) * (1.0 if _random.randf() < 0.5 else -1.0)
	var spawn := Transform3D(Basis.IDENTITY, global_transform * point)
	var velocity := global_basis * direction * speed * METRES_PER_UNIT
	emitter.emit_particle(spawn, velocity, Color.WHITE, Color(life, size, spin, _random.randf()), EMIT_FLAGS)


func _sample(keys: Array, time: float) -> float:
	if time <= keys[0].x:
		return keys[0].y
	for index in range(1, keys.size()):
		var finish: Vector4 = keys[index]
		if time <= finish.x:
			var begin: Vector4 = keys[index - 1]
			return cubic_interpolate(begin.y, finish.y, finish.y - 2.0 * begin.w,
					begin.y + 2.0 * finish.z, inverse_lerp(begin.x, finish.x, time))
	return keys.back().y
