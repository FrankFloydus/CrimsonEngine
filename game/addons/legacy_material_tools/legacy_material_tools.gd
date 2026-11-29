@tool
extends EditorPlugin

const Generator := preload("surface_map_generator.gd")
const SurfaceMapsPanel := preload("surface_maps_panel.gd")


class MaterialInspector extends EditorInspectorPlugin:
	var queue_job: Callable
	var queue_bake: Callable

	func _can_handle(object: Object) -> bool:
		return object.is_class(&"LegacySpecularMaterial3D") and SurfaceMapsPanel.supports_material(object)

	func _parse_begin(object: Object) -> void:
		var panel := SurfaceMapsPanel.new()
		panel.setup(object as Material, queue_job, queue_bake)
		add_custom_control(panel)


var _material_inspector: MaterialInspector
var _jobs: Array[Dictionary] = []


func _enter_tree() -> void:
	_material_inspector = MaterialInspector.new()
	_material_inspector.queue_job = _queue_job
	_material_inspector.queue_bake = _queue_bake
	add_inspector_plugin(_material_inspector)
	set_process(false)


func _exit_tree() -> void:
	remove_inspector_plugin(_material_inspector)
	set_process(false)
	for job in _jobs:
		var thread: Thread = job.thread
		thread.wait_to_finish()
	_jobs.clear()


func _queue_job(source: Image, limit: int, settings: Dictionary, bake: bool, receive: Callable) -> Error:
	if _jobs.size() >= 3:
		return ERR_BUSY
	for job in _jobs:
		if bake and job.bake:
			return ERR_BUSY

	var worker := func() -> Dictionary:
		return Generator.generate(source, limit, settings, bake)
	var thread := Thread.new()
	var error := thread.start(worker, Thread.PRIORITY_LOW)
	if error == OK:
		_jobs.append({"thread": thread, "receive": receive, "bake": bake})
		set_process(true)
	return error


func _queue_bake(source: Image, limit: int, config: Dictionary, material: Material, inform: Callable) -> Error:
	var expected := {}
	for property in SurfaceMapsPanel.TRACKED_PROPERTIES:
		expected[property] = material.get(property)
	expected[&"albedo_texture"] = material.get(&"albedo_texture")
	return _queue_job(source, limit, config.options, true, _commit_bake.bind(material, expected, config, inform))


func _commit_bake(maps: Dictionary, material: Material, expected: Dictionary, config: Dictionary, inform: Callable) -> void:
	var message := _apply_bake(maps, material, expected, config)
	if inform.is_valid():
		inform.call(message)


func _apply_bake(maps: Dictionary, material: Material, expected: Dictionary, config: Dictionary) -> String:
	if maps.has("error"):
		return maps.error
	if not SurfaceMapsPanel.supports_material(material):
		return "The target material no longer exposes the map properties."
	for property in expected:
		if material.get(property) != expected[property]:
			return "The material changed during generation. Generate all maps again."
	var assignments := {&"normal_enabled": true, &"gloss_from_normal_alpha": false}
	for map in SurfaceMapsPanel.MAP_SLOTS:
		var texture := ImageTexture.create_from_image(maps[map])
		texture.resource_name = "%s from Diffuse" % String(map).capitalize()
		assignments[SurfaceMapsPanel.MAP_SLOTS[map]] = texture

	var history := get_undo_redo()
	history.create_action("Generate All Surface Maps", UndoRedo.MERGE_DISABLE, material)
	for property in assignments:
		history.add_do_property(material, property, assignments[property])
		history.add_undo_property(material, property, expected[property])
	var meta := SurfaceMapsPanel.SETTINGS_META
	var previous: Variant = material.get_meta(meta) if material.has_meta(meta) else null
	history.add_do_method(material, &"set_meta", meta, config)
	history.add_undo_method(material, &"set_meta", meta, previous)
	history.add_do_method(material, &"emit_changed")
	history.add_undo_method(material, &"emit_changed")
	history.commit_action()
	return "Normal, specular, and shininess assigned. Save the material to keep them."


func _process(_delta: float) -> void:
	for i in range(_jobs.size() - 1, -1, -1):
		var job: Dictionary = _jobs[i]
		var thread: Thread = job.thread
		if thread.is_alive():
			continue
		var maps: Dictionary = thread.wait_to_finish()
		_jobs.remove_at(i)
		var receive: Callable = job.receive
		if receive.is_valid():
			receive.call(maps)
	set_process(not _jobs.is_empty())
