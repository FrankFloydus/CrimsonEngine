@tool
extends Marker3D

const REFERENCE_SIZE := Vector2(8.36, 8.30)
const PROJECTION_X := &"pool_foam_project_x"
const PROJECTION_Z := &"pool_foam_project_z"
const TUNING := &"pool_foam_tuning"
const FOAM_LAYER_GROUP := &"receiving_pool_foam_layer"

@export_group("Whitewater")
## Width across local X and length along local Z, in metres at unit scale.
@export_custom(PROPERTY_HINT_LINK, "suffix:m") var footprint := REFERENCE_SIZE:
	set(value):
		footprint = value.max(Vector2(0.05, 0.05))
		_sync()
## Overall whitewater intensity within the projected footprint. Zero clears the effect from both water surfaces.
@export_range(0.0, 2.0, 0.01) var strength := 1.0:
	set(value):
		strength = maxf(value, 0.0)
		_sync()
## Multiplier for the animation rate of the foam film. Zero holds the foam pattern in place.
@export_range(0.0, 3.0, 0.01) var animation_speed := 1.0:
	set(value):
		animation_speed = maxf(value, 0.0)
		_sync()
## Controls how gradually the whitewater fades before the edge of the footprint.
@export_range(0.05, 0.95, 0.01) var edge_softness := 0.62:
	set(value):
		edge_softness = clampf(value, 0.05, 0.95)
		_sync()
## Intensity of the compact whitewater where the fall strikes the pool.
@export_range(0.0, 2.0, 0.01) var contact_band_strength := 1.0:
	set(value):
		contact_band_strength = maxf(value, 0.0)
		_sync()

@export_group("Water Surfaces")
## Pool surface mesh that receives the projected whitewater. Its children in the receiving_pool_foam_layer group also receive it.
@export var receiving_surface: MeshInstance3D:
	set(value):
		_clear_surface(receiving_surface)
		receiving_surface = value
		_sync()
## Optional mesh where the falling water meets the pool. Assign it to carry the same whitewater footprint across the join.
@export var waterfall_transition: MeshInstance3D:
	set(value):
		_clear_surface(waterfall_transition)
		waterfall_transition = value
		_sync()

func _ready() -> void:
	set_notify_transform(true)
	_sync()

func _exit_tree() -> void:
	_clear_surface(receiving_surface)
	_clear_surface(waterfall_transition)

func _notification(what: int) -> void:
	if what == NOTIFICATION_TRANSFORM_CHANGED or what == NOTIFICATION_VISIBILITY_CHANGED:
		_sync()

func _sync() -> void:
	if not is_inside_tree():
		return
	var transform_now := global_transform
	if not is_visible_in_tree() or strength <= 0.0 or not transform_now.is_finite() or absf(transform_now.basis.determinant()) < 0.000001:
		_clear_surface(receiving_surface)
		_clear_surface(waterfall_transition)
		return

	var inverse := transform_now.affine_inverse()
	var scale_to_reference := REFERENCE_SIZE / footprint
	var row_x := Vector4(inverse.basis.x.x, inverse.basis.y.x, inverse.basis.z.x, inverse.origin.x) * scale_to_reference.x
	var row_z := Vector4(inverse.basis.x.z, inverse.basis.y.z, inverse.basis.z.z, inverse.origin.z) * scale_to_reference.y
	var tuning := Vector4(strength, animation_speed, edge_softness, contact_band_strength)
	_apply_to_surface(receiving_surface, row_x, row_z, tuning)
	_apply_to_surface(waterfall_transition, row_x, row_z, tuning)

func _apply_to_surface(surface: MeshInstance3D, row_x: Vector4, row_z: Vector4, tuning: Vector4) -> void:
	if not is_instance_valid(surface):
		return
	_apply_parameters(surface, row_x, row_z, tuning)
	for child in surface.get_children():
		if child is MeshInstance3D and child.is_in_group(FOAM_LAYER_GROUP):
			_apply_parameters(child, row_x, row_z, tuning)

func _apply_parameters(surface: MeshInstance3D, row_x: Vector4, row_z: Vector4, tuning: Vector4) -> void:
	surface.set_instance_shader_parameter(PROJECTION_X, row_x)
	surface.set_instance_shader_parameter(PROJECTION_Z, row_z)
	surface.set_instance_shader_parameter(TUNING, tuning)

func _clear_surface(surface: MeshInstance3D) -> void:
	if not is_instance_valid(surface):
		return
	surface.set_instance_shader_parameter(TUNING, null)
	for child in surface.get_children():
		if child is MeshInstance3D and child.is_in_group(FOAM_LAYER_GROUP):
			child.set_instance_shader_parameter(TUNING, null)
