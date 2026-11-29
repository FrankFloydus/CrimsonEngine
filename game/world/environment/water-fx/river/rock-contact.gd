@tool
extends Marker3D

const DEFAULT_FLOW_SPEED := 1.45

@export_group("Rock Contact")
## Width across the flow and length along it, in metres. Local +Z is downstream.
@export var rock_size := Vector2(1.03, 0.95):
	set(value):
		rock_size = value.clamp(Vector2(0.1, 0.1), Vector2(30.0, 30.0))
		_queue_refresh()
## Small offset above the visible water surface, in metres.
@export_range(-0.1, 0.1, 0.001) var surface_offset := 0.012:
	set(value):
		surface_offset = clampf(value, -0.1, 0.1)
		_queue_refresh()

@export_group("Foam and Wake")
## Distance in metres over which the two foam trails fade behind the rock, along local +Z.
@export_range(0.15, 30.0, 0.01) var wake_length := 2.18:
	set(value):
		wake_length = clampf(value, 0.15, 30.0)
		_queue_refresh()
## Local flow speed in metres per second. Zero pauses the foam animation.
@export_range(0.0, 12.0, 0.01) var flow_speed := DEFAULT_FLOW_SPEED:
	set(value):
		flow_speed = clampf(value, 0.0, 12.0)
		_queue_refresh()
## Opacity of the foam that hugs the upstream waterline. Zero hides this foam layer.
@export_range(0.0, 1.0, 0.01) var contact_opacity := 0.36:
	set(value):
		contact_opacity = clampf(value, 0.0, 1.0)
		_queue_refresh()
## Opacity of the foam trails downstream of the rock. Zero hides the wake.
@export_range(0.0, 1.0, 0.01) var wake_opacity := 0.20:
	set(value):
		wake_opacity = clampf(value, 0.0, 1.0)
		_queue_refresh()

@export_group("Airborne Splash")
## Emit airborne droplets at the upstream edge of the rock. Surface foam and wake are controlled separately.
@export var splash_enabled := true:
	set(value):
		splash_enabled = value
		_queue_refresh()
## Uniform scale multiplier for the airborne splash. Use 1 for the original size.
@export_range(0.1, 6.0, 0.01) var splash_size := 0.91:
	set(value):
		splash_size = clampf(value, 0.1, 6.0)
		_queue_refresh()
## Opacity multiplier for airborne droplets. Zero makes the droplets invisible.
@export_range(0.0, 1.0, 0.01) var splash_opacity := 0.46:
	set(value):
		splash_opacity = clampf(value, 0.0, 1.0)
		_queue_refresh()
## Offset in metres from the upstream waterline. Uses local X across the flow, Y up, and +Z downstream.
@export var splash_offset := Vector3(0.0, 0.025, 0.025):
	set(value):
		splash_offset = value
		_queue_refresh()

@onready var _foam: MeshInstance3D = $SurfaceFoamAndWake
@onready var _splash: Node3D = $AirborneSplashDrops

var _refresh_pending := false
var _last_radii := Vector2.ZERO
var _last_wake_length := 0.0


func _ready() -> void:
	_refresh()


func _queue_refresh() -> void:
	if not is_node_ready() or _refresh_pending:
		return
	_refresh_pending = true
	_refresh.call_deferred()


func _refresh() -> void:
	_refresh_pending = false
	if not is_inside_tree():
		return

	var radii := rock_size * 0.5
	if radii != _last_radii or wake_length != _last_wake_length:
		_foam.mesh = _make_foam_support(radii)
		_last_radii = radii
		_last_wake_length = wake_length

	_foam.position.y = surface_offset
	var foam_material := _foam.material_override as ShaderMaterial
	if foam_material:
		foam_material.set_shader_parameter(&"rock_radii", radii)
		foam_material.set_shader_parameter(&"wake_length", wake_length)
		# The shared shader uses flow speed as a motion gate. Its periods
		# determine how fast the texture actually moves above that gate.
		var period_scale := DEFAULT_FLOW_SPEED / maxf(flow_speed, 0.01)
		foam_material.set_shader_parameter(&"flow_speed", 0.0 if flow_speed == 0.0 else maxf(0.75, flow_speed))
		foam_material.set_shader_parameter(&"bow_scroll_period", 5.3333 * period_scale)
		foam_material.set_shader_parameter(&"wake_scroll_period", 3.3333 * period_scale)
		foam_material.set_shader_parameter(&"contact_opacity", contact_opacity)
		foam_material.set_shader_parameter(&"wake_opacity", wake_opacity)

	_splash.position = Vector3(0.0, 0.0, -radii.y) + splash_offset
	_splash.scale = Vector3.ONE * splash_size
	_splash.visible = splash_enabled
	for child in _splash.get_children():
		var particles := child as GPUParticles3D
		if not particles:
			continue
		particles.emitting = splash_enabled
		var quad := particles.draw_pass_1 as QuadMesh
		var material := quad.material as ShaderMaterial if quad else null
		if material:
			material.set_shader_parameter(&"opacity", splash_opacity)


func _make_foam_support(radii: Vector2) -> ArrayMesh:
	var half_width := radii.x * 1.65 + 0.10
	var front := -radii.y * 1.60 - 0.10
	var end_of_foam := maxf(radii.y * 1.65, wake_length + radii.y * 0.08)
	var back := front + (end_of_foam - front) / 0.80
	# UV fades smoothly at the mesh edge. UV2 contains metre coordinates
	# around the rock, as required by the shared contact shader.
	var coords := PackedVector2Array([
		Vector2(-half_width, front), Vector2(half_width, front),
		Vector2(half_width, back), Vector2(-half_width, back),
	])
	var vertices := PackedVector3Array()
	for point in coords:
		vertices.append(Vector3(point.x, 0.0, point.y))
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = PackedVector3Array([Vector3.UP, Vector3.UP, Vector3.UP, Vector3.UP])
	arrays[Mesh.ARRAY_TEX_UV] = PackedVector2Array([Vector2.ZERO, Vector2.RIGHT, Vector2.ONE, Vector2.DOWN])
	arrays[Mesh.ARRAY_TEX_UV2] = coords
	arrays[Mesh.ARRAY_INDEX] = PackedInt32Array([0, 1, 2, 0, 2, 3])
	var surface := ArrayMesh.new()
	surface.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return surface
