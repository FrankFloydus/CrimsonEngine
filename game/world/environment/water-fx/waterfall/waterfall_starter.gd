@tool
extends Node3D

const REFERENCE_WIDTH := 6.0
const REFERENCE_DROP := 5.0
const REFERENCE_RUN := 2.8
const REFERENCE_UPSTREAM := 1.2
const REFERENCE_FLOW_SPEED := 2.1
const MINIMUM_DROP := 0.05
const MINIMUM_RENDER_RUN := 0.075

@export_group("Waterfall Dimensions")
## Width of the waterfall crest in metres. Also scales the approach, pool and width of the spray.
@export_range(0.2, 80.0, 0.05, "or_greater", "suffix:m") var width := REFERENCE_WIDTH:
	set(value):
		width = maxf(value, 0.2)
		_queue_layout()
## Default vertical drop from the Crest to the Toe in metres. Moving the Toe marker adds an offset to this drop.
@export_range(0.05, 120.0, 0.05, "or_greater", "suffix:m") var drop := REFERENCE_DROP:
	set(value):
		drop = maxf(value, MINIMUM_DROP)
		_queue_layout()
## Default horizontal distance in metres from the Crest to the Toe along the placement heading. Moving the Toe marker adds an offset.
@export_range(0.0, 60.0, 0.05, "or_greater", "suffix:m") var run := REFERENCE_RUN:
	set(value):
		run = maxf(value, 0.0)
		_queue_layout()

@export_group("Waterfall Flow")
## Approach current in metres per second. Controls how fast surface details move as water enters the fall.
@export_range(0.1, 12.0, 0.05, "or_greater", "suffix:m/s") var entry_flow_speed := REFERENCE_FLOW_SPEED:
	set(value):
		entry_flow_speed = maxf(value, 0.1)
		_queue_layout()
## Acceleration in metres per second squared along the fall face. Increase it to speed up moving detail toward the toe.
@export_range(0.0, 12.0, 0.05, "or_greater", "suffix:m/s^2") var flow_acceleration := 7.5:
	set(value):
		flow_acceleration = maxf(value, 0.0)
		_queue_layout()

@export_storage var _placed_crest := Vector3.ZERO
@export_storage var _placed_heading := Vector3.BACK

var _layout_queued := false

@onready var _crest_placement := $CrestPlacement as Node3D
@onready var _crest := $CrestPlacement/Crest as Marker3D
@onready var _toe_placement := $ToePlacement as Node3D
@onready var _toe := $ToePlacement/Toe as Marker3D
@onready var _face := $Face as Node3D
@onready var _approach := $Approach as Node3D
@onready var _impact := $Impact as Node3D
@onready var _pool := $Impact/Pool as Node3D
@onready var _spray := $Impact/ShortSplash as GPUParticles3D


func _ready() -> void:
	_crest.connect(&"offset_changed", _queue_layout)
	_toe.connect(&"offset_changed", _queue_layout)
	_apply_layout()


## Place the anchors in this scene's local coordinates, including before it enters the tree.
func set_endpoints(crest_local: Vector3, toe_local: Vector3) -> bool:
	var delta := toe_local - crest_local
	if not delta.is_finite() or -delta.y < MINIMUM_DROP:
		return false
	var horizontal := Vector3(delta.x, 0.0, delta.z)
	_placed_crest = crest_local
	_placed_heading = horizontal.normalized() if horizontal.length_squared() > 0.0 else Vector3.BACK
	drop = -delta.y
	run = horizontal.length()
	var crest_marker := get_node("CrestPlacement/Crest") as Marker3D
	var toe_marker := get_node("ToePlacement/Toe") as Marker3D
	crest_marker.position = Vector3.ZERO
	toe_marker.position = Vector3.ZERO
	_queue_layout()
	return true


func _queue_layout() -> void:
	if not is_node_ready() or _layout_queued:
		return
	_layout_queued = true
	_apply_layout.call_deferred()


func _anchor_delta() -> Vector3:
	return _placed_heading * run + Vector3.DOWN * drop + _toe.position


func _get_configuration_warnings() -> PackedStringArray:
	if not is_instance_valid(_toe):
		return []
	var delta := _anchor_delta()
	if -delta.y < MINIMUM_DROP:
		return ["Place Toe at least 5 cm below Crest."]
	return []


func _apply_layout() -> void:
	_layout_queued = false
	if not is_node_ready():
		return
	_crest_placement.position = _placed_crest
	var crest_position := _placed_crest + _crest.position
	var delta := _anchor_delta()
	_toe_placement.position = crest_position + delta - _toe.position
	var horizontal := Vector3(delta.x, 0.0, delta.z)
	var valid := -delta.y >= MINIMUM_DROP
	if Engine.is_editor_hint():
		update_configuration_warnings()
	if not valid:
		return
	var forward := horizontal.normalized() if horizontal.length_squared() > 0.000001 else _placed_heading
	var basis := Basis(Vector3.UP.cross(forward), Vector3.UP, forward)
	var width_scale := width / REFERENCE_WIDTH
	var run_scale := maxf(horizontal.length(), MINIMUM_RENDER_RUN) / REFERENCE_RUN
	_face.transform = Transform3D(basis.scaled_local(Vector3(width_scale, -delta.y / REFERENCE_DROP, run_scale)), crest_position)
	var approach_end := basis.z * (REFERENCE_UPSTREAM * (1.0 - run_scale))
	_approach.transform = Transform3D(basis.scaled_local(Vector3(width_scale, 1.0, 1.0)), crest_position + approach_end)
	_impact.transform = Transform3D(basis, crest_position + delta)
	_pool.scale.x = width_scale
	_apply_flow()


func _apply_flow() -> void:
	for component: MeshInstance3D in [$Face/WaterSheet, $Face/WaterCore, $Face/ImmersedTail]:
		var material := component.material_override as ShaderMaterial
		if material:
			material.set_shader_parameter(&"flow_rate", entry_flow_speed)
			material.set_shader_parameter(&"flow_acceleration", flow_acceleration)
	var flow_ratio := entry_flow_speed / REFERENCE_FLOW_SPEED
	var face_foam := $Face/FaceWhitewater.material_override as ShaderMaterial
	if face_foam:
		face_foam.set_shader_parameter(&"scroll_period", clampf(3.2 / flow_ratio, 0.1, 30.0))
	$Approach/CrestFoam.set_instance_shader_parameter(&"flow_scale", flow_ratio)
	for surface: MeshInstance3D in [$Approach/UpperWater, $Impact/Pool/LowerWater]:
		var material := surface.material_override as ShaderMaterial
		if material:
			material.set_shader_parameter(&"water_river_flow_speed", entry_flow_speed)
	var emitter := _spray.process_material as ShaderMaterial
	if emitter:
		emitter.set_shader_parameter(&"strike_width", width)
	_spray.visibility_aabb = AABB(Vector3(-0.5 * width - 3.0, -0.35, -0.65), Vector3(width + 6.0, 3.2, 10.0))
