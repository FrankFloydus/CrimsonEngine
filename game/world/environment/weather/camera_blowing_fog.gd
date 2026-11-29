@tool
extends Node3D

@export_range(0.0, 2.0, 0.01) var opacity := 1.0
@export_range(0.01, 5.0, 0.01, "suffix:s") var fade_in_seconds := 1.0
@export_range(0.01, 5.0, 0.01, "suffix:s") var fade_out_seconds := 0.9666653

@onready var _field: GPUParticles3D = $BlowingFog
@onready var _material := _field.material_override as ShaderMaterial

var _camera: Camera3D
var _active := false
var _fade_elapsed := 0.0
var _fade_from := 0.0
var _weight := 0.0


func _ready() -> void:
	_material = _material.duplicate() as ShaderMaterial
	_field.material_override = _material
	_material.set_shader_parameter(&"effect_opacity", 0.0)
	hide()
	set_process(false)


func set_weather_active(active: bool, camera: Camera3D) -> void:
	_camera = camera
	if is_instance_valid(_camera):
		_material.set_shader_parameter(&"camera_near", _camera.near)
	else:
		active = false
	if active == _active:
		return
	_active = active
	_fade_elapsed = 0.0
	_fade_from = _weight
	if _active and not visible:
		global_transform = _camera.get_camera_transform()
		show()
		_field.restart()
		_field.emitting = true
	set_process(true)


func _process(delta: float) -> void:
	if is_instance_valid(_camera):
		global_transform = _camera.get_camera_transform()
	elif _active:
		set_weather_active(false, null)
	var duration := fade_in_seconds if _active else fade_out_seconds
	if _fade_elapsed >= duration:
		return
	_fade_elapsed = minf(_fade_elapsed + delta, duration)
	_weight = lerpf(_fade_from, 1.0 if _active else 0.0, smoothstep(0.0, duration, _fade_elapsed))
	_material.set_shader_parameter(&"effect_opacity", _weight * opacity)
	if not _active and _fade_elapsed >= duration:
		_field.emitting = false
		hide()
		set_process(false)
