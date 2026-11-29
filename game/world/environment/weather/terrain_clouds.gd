@tool
extends Node3D
## World cloud banks with weather-driven materials and terrain depth testing.

const StaticRecords := preload("res://world/environment/weather/sky_static_records.gd")
const BankMaterial := preload("res://world/environment/weather/cloud_banks/cloud_bank_material.tres")
const CloudBankAnchor := preload("res://world/environment/weather/cloud_banks/cloud_bank_anchor.gd")
const COVERAGE_FORMS := [0x0002630D, 0x00027289, 0x0002730F]
const BANK_MODELS := [
	preload("res://world/environment/weather/cloud_banks/ridge_bank.tscn"),
	preload("res://world/environment/weather/cloud_banks/lee_plume.tscn"),
	preload("res://world/environment/weather/cloud_banks/low_cloud_shelf.tscn"),
]
const DEFAULT_ANCHORS := [
	Vector3(1690.0, 72.0, 3000.0), Vector3(2530.0, 105.0, 2780.0),
	Vector3(2040.0, 101.0, 3890.0), Vector3(3100.0, 142.0, 3500.0),
	Vector3(3540.0, 152.0, 4460.0), Vector3(4500.0, 117.0, 3680.0),
	Vector3(5520.0, 113.0, 4250.0), Vector3(5770.0, 87.0, 4020.0),
	Vector3(5920.0, 102.0, 4390.0), Vector3(5740.0, 189.0, 4680.0),
]
const DEFAULT_STATIC_FORMS := [
	0x000273F3, 0x000273E8, 0x000273E9,
	0x0002630D, 0x000274B8, 0x000274B7,
	0x0010C4AD, 0x02008418, 0x0010C4AB, 0x0200840A,
]

var _streaming: StreamingWorld
var _anchors := PackedVector3Array()
var _static_forms := PackedInt32Array()
var _marker_root: Node3D
var _markers: Array[CloudBankAnchor] = []
var _banks: Array[Node3D] = []
var _models: Array[PackedScene] = []
var _bank_surfaces: Array[Array] = []
var _material := BankMaterial.duplicate() as ShaderMaterial
var _offset := Vector3.ZERO
var _drift := 0.0


func _init(streaming: StreamingWorld) -> void:
	_streaming = streaming


func _ready() -> void:
	_material.set_shader_parameter(&"in_weather", true)
	if is_instance_valid(_streaming):
		_streaming.origin_shifted.connect(_set_origin)
		_set_origin(_streaming.get_origin_offset())


func configure(anchors: PackedVector3Array, atlas: Texture2D, static_forms: PackedInt32Array = PackedInt32Array(), models: Array[PackedScene] = []) -> void:
	if is_instance_valid(_marker_root) or not _markers.is_empty():
		_set_marker_root(null)
		_clear_banks()
		_anchors.clear()
	_material.set_shader_parameter(&"bank_atlas", atlas)
	if atlas == null:
		hide()
		return
	_static_forms = static_forms
	if _anchors == anchors and _models == models:
		return
	_anchors = anchors
	_models.assign(models)
	_clear_banks()
	for i in anchors.size():
		var preset: PackedScene = _models[i] if i < _models.size() else null
		var bank := _add_bank(preset, i)
		bank.rotation.y = float(i) * 1.618
		bank.scale = Vector3.ONE * (0.88 + float(i % 4) * 0.09)
	_set_origin(_offset)


func configure_markers(layout: Node3D, atlas: Texture2D) -> void:
	_material.set_shader_parameter(&"bank_atlas", atlas)
	if layout == _marker_root:
		return
	_set_marker_root(layout)
	_rebuild_marker_banks()


func _set_marker_root(layout: Node3D) -> void:
	if is_instance_valid(_marker_root):
		_marker_root.child_order_changed.disconnect(_rebuild_marker_banks)
	for marker in _markers:
		if is_instance_valid(marker):
			marker.model_changed.disconnect(_rebuild_marker_banks)
	_markers.clear()
	_marker_root = layout
	if is_instance_valid(_marker_root):
		_marker_root.child_order_changed.connect(_rebuild_marker_banks, CONNECT_DEFERRED)


func _rebuild_marker_banks() -> void:
	if not is_instance_valid(_marker_root) or not is_inside_tree():
		return
	for marker in _markers:
		if is_instance_valid(marker):
			marker.model_changed.disconnect(_rebuild_marker_banks)
	_markers.clear()
	_clear_banks()
	for child in _marker_root.get_children():
		if child is CloudBankAnchor:
			var marker := child as CloudBankAnchor
			_add_bank(marker.bank_model, _markers.size())
			_markers.append(marker)
			marker.model_changed.connect(_rebuild_marker_banks, CONNECT_DEFERRED)
	_sync_marker_transforms()


func _clear_banks() -> void:
	for bank in _banks:
		remove_child(bank)
		bank.queue_free()
	_banks.clear()
	_bank_surfaces.clear()


func _add_bank(preset: PackedScene, index: int) -> Node3D:
	var model: PackedScene = BANK_MODELS[index % BANK_MODELS.size()] if preset == null else preset
	var created := model.instantiate()
	var bank := created as Node3D
	if bank == null:
		created.free()
		bank = Node3D.new()
	bank.name = "CloudBank%d" % (index + 1)
	bank.hide()
	add_child(bank)
	_banks.append(bank)
	var surfaces: Array[MeshInstance3D] = []
	_collect_surfaces(bank, surfaces)
	_bank_surfaces.append(surfaces)
	for surface_index in surfaces.size():
		var surface := surfaces[surface_index]
		surface.material_override = _material
		surface.set_instance_shader_parameter(&"phase", fposmod(float(index) * 0.382 + float(surface_index) * 0.31, 1.0))
	return bank


func _collect_surfaces(node: Node, surfaces: Array[MeshInstance3D]) -> void:
	if node is MeshInstance3D:
		surfaces.append(node)
	for child in node.get_children():
		_collect_surfaces(child, surfaces)


func _set_origin(offset: Vector3) -> void:
	_offset = offset
	if not _markers.is_empty() or is_instance_valid(_marker_root):
		_sync_marker_transforms()
		return
	for i in _banks.size():
		var position_in_world := _anchors[i] - offset
		if is_instance_valid(_streaming):
			position_in_world = _streaming.to_global(position_in_world)
		_banks[i].global_position = position_in_world


func _sync_marker_transforms() -> void:
	for i in _markers.size():
		var marker := _markers[i]
		if is_instance_valid(marker) and marker.is_inside_tree():
			var pose := marker.global_transform
			if _banks[i].global_transform != pose:
				_banks[i].global_transform = pose


func advance(wind: Vector2, delta: float) -> void:
	_sync_marker_transforms()
	_drift = fposmod(_drift + wind.dot(Vector2(0.68, 0.73)) * delta * 0.0008, 1.0)
	if visible:
		_material.set_shader_parameter(&"drift", _drift)


func sample(density: float, color: Color, lod_color: Color, weather_mix: Dictionary = {}) -> void:
	if density <= 0.003 or _banks.is_empty() or _material.get_shader_parameter(&"bank_atlas") == null:
		hide()
		return
	var any_visible := false
	for i in _banks.size():
		var bank := _banks[i]
		var visibility := Vector2.ONE
		var opacity := 1.0
		if not _markers.is_empty():
			var marker := _markers[i]
			if not is_instance_valid(marker) or not marker.is_visible_in_tree():
				bank.hide()
				continue
			opacity = clampf(marker.opacity, 0.0, 1.0)
			if not weather_mix.is_empty():
				var coverage := clampi(marker.weather_coverage, 0, COVERAGE_FORMS.size() - 1)
				visibility = StaticRecords.sample(COVERAGE_FORMS[coverage], weather_mix)
		elif not weather_mix.is_empty():
			var form: int = _static_forms[i] if i < _static_forms.size() else DEFAULT_STATIC_FORMS[i % DEFAULT_STATIC_FORMS.size()]
			visibility = StaticRecords.sample(form, weather_mix)
		# The source renderer culls a placed static once its membership drops below 0.01.
		bank.visible = visibility.x >= 0.01 and opacity > 0.0
		if bank.visible:
			any_visible = true
			for surface: MeshInstance3D in _bank_surfaces[i]:
				surface.set_instance_shader_parameter(&"source_opacity", visibility.x * visibility.y * opacity)
	visible = any_visible
	_material.set_shader_parameter(&"density", density)
	_material.set_shader_parameter(&"bank_color", Vector3(color.r, color.g, color.b))
	_material.set_shader_parameter(&"distant_color", Vector3(lod_color.r, lod_color.g, lod_color.b))


func set_lightning(strength: float) -> void:
	_material.set_shader_parameter(&"flash", strength)
