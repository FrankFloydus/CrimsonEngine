@tool
extends Path3D

# CrimsonRiver supports a maximum of 256 centerline vertices, with at
# most 6000 m between any two. Retain every authored anchor when sampling.
const MAX_RIVER_POINTS := 256
const MAX_NATIVE_SEGMENT_LENGTH := 6000.0
const SAMPLE_SPACING := 1.5
const FOAM_TEXTURE := preload("res://world/materials/cascade_flow_fields.png")

## Full bank-to-bank width in metres when an anchor has no override.
@export_range(0.5, 100.0, 0.1, "or_greater", "suffix:m") var width := 4.0:
	set(value):
		width = value
		_queue_surface_sync()

## Full width at each path anchor, in upstream-to-downstream order.
## Zero or a missing entry uses Width.
@export var control_point_widths := PackedFloat32Array():
	set(value):
		control_point_widths = value
		_queue_surface_sync()

## Speed of the current in metres per second, along the path from its first anchor to its last.
@export_range(0.0, 10.0, 0.05, "or_greater", "suffix:m/s") var flow_speed := 1.45:
	set(value):
		flow_speed = value
		_queue_surface_sync()

## Shared water appearance preset. Leave empty to use the default river appearance.
@export var water_profile: CrimsonWaterProfile:
	set(value):
		water_profile = value
		_queue_surface_sync()

var _sync_pending := false
var _sample_error := ""


func _enter_tree() -> void:
	if not curve_changed.is_connected(_queue_surface_sync):
		curve_changed.connect(_queue_surface_sync)
	_queue_surface_sync()


## The generated native water node is available after the first deferred update.
func get_river_surface() -> CrimsonRiver:
	return get_node_or_null(^"RiverSurface") as CrimsonRiver


## Downstream tangent in world space at the closest point on the authored path.
## Returns zero until the path has a usable length.
func get_path_flow_direction(global_position: Vector3) -> Vector3:
	if curve == null or curve.point_count < 2 or curve.closed:
		return Vector3.ZERO
	var length := curve.get_baked_length()
	if length <= 0.001:
		return Vector3.ZERO
	var offset := curve.get_closest_offset(to_local(global_position))
	var before := curve.sample_baked(maxf(0.0, offset - 0.15))
	var after := curve.sample_baked(minf(length, offset + 0.15))
	return (global_basis * (after - before)).normalized()


func _get_configuration_warnings() -> PackedStringArray:
	if curve == null or curve.point_count < 2:
		return PackedStringArray(["Draw at least two path points in upstream-to-downstream order."])
	if curve.closed:
		return PackedStringArray(["A river needs an open path. Turn off Closed Curve in the path toolbar."])
	if curve.point_count > MAX_RIVER_POINTS:
		return PackedStringArray(["A river supports at most %d path points." % MAX_RIVER_POINTS])
	if not _sample_error.is_empty():
		return PackedStringArray([_sample_error])
	return PackedStringArray()


func _queue_surface_sync() -> void:
	if is_inside_tree() and not _sync_pending:
		_sync_pending = true
		_sync_surface.call_deferred()


func _sync_surface() -> void:
	_sync_pending = false
	if not is_inside_tree():
		return
	var surface := get_river_surface()
	if surface == null:
		surface = CrimsonRiver.new()
		surface.name = &"RiverSurface"
		surface.cascade_foam_texture = FOAM_TEXTURE
		add_child(surface, false, Node.INTERNAL_MODE_BACK)

	surface.water_profile = water_profile
	surface.flow_speed = maxf(0.0, flow_speed) if is_finite(flow_speed) else 0.0
	surface.default_width = _default_width()
	_sample_error = ""
	_sync_centerline(surface)
	update_configuration_warnings()


func _default_width() -> float:
	return maxf(0.5, width) if is_finite(width) else 4.0


func _anchor_width(index: int) -> float:
	if index < control_point_widths.size():
		var override := control_point_widths[index]
		if is_finite(override) and override > 0.0:
			return maxf(0.5, override)
	return _default_width()


func _sync_centerline(surface: CrimsonRiver) -> void:
	if curve == null or curve.point_count < 2 or curve.closed or curve.point_count > MAX_RIVER_POINTS:
		surface.points = PackedVector3Array()
		surface.widths = PackedFloat32Array()
		return

	var segment_count := curve.point_count - 1
	var requested_extras := PackedInt32Array()
	requested_extras.resize(segment_count)
	var total_extras := 0
	for index in segment_count:
		var start := curve.get_point_position(index)
		var finish := curve.get_point_position(index + 1)
		var out_handle := curve.get_point_out(index)
		var in_handle := curve.get_point_in(index + 1)
		var span := out_handle.length() + (finish + in_handle).distance_to(start + out_handle) + in_handle.length()
		if not is_finite(span):
			_clear_invalid_centerline(surface, "The river path contains a non-finite control point or handle.")
			return
		var intervals := ceili(minf(span / SAMPLE_SPACING, MAX_RIVER_POINTS - 1))
		requested_extras[index] = maxi(0, intervals - 1)
		total_extras += requested_extras[index]

	# Distribute the remaining native slots proportionally. Even on a long
	# river, all authored anchors and the upstream/downstream endpoints survive.
	var extra_budget := mini(total_extras, MAX_RIVER_POINTS - curve.point_count)
	var fractional_budget := float(extra_budget) / maxi(1, total_extras)
	var cumulative_request := 0
	var assigned_extras := 0
	var points := PackedVector3Array([curve.get_point_position(0)])
	var widths := PackedFloat32Array([_anchor_width(0)])
	for index in segment_count:
		cumulative_request += requested_extras[index]
		var allocated := roundi(cumulative_request * fractional_budget)
		var intervals := 1 + allocated - assigned_extras
		assigned_extras = allocated
		var start_width := _anchor_width(index)
		var end_width := _anchor_width(index + 1)
		for sample_index in range(1, intervals + 1):
			var fraction := float(sample_index) / intervals
			var point := curve.sample(index, fraction)
			if not point.is_finite() or points[points.size() - 1].distance_to(point) > MAX_NATIVE_SEGMENT_LENGTH:
				_clear_invalid_centerline(surface, "The river is too long or has an invalid path section. Shorten the reach.")
				return
			points.append(point)
			widths.append(lerpf(start_width, end_width, fraction))
	surface.points = points
	surface.widths = widths


func _clear_invalid_centerline(surface: CrimsonRiver, message: String) -> void:
	_sample_error = message
	surface.points = PackedVector3Array()
	surface.widths = PackedFloat32Array()
