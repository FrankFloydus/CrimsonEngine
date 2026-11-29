extends "test_landscape_ramp_viewport.gd"

const PROCEDURAL_SCRIPT := """@tool
extends CrimsonTerrainScriptBrush

func _render_landscape_layer(target_type: StringName, _weight_target: StringName, combined: Image) -> Image:
	if target_type == &"height":
		combined.set_pixel(19, 21, Color(position.y, 0, 0, 1))
	elif target_type == &"weight":
		combined.set_pixel(19, 21, Color(0.75, 0, 0, 1))
	elif target_type == &"visibility":
		combined.set_pixel(19, 21, Color(1, 0, 0, 1))
	return combined
"""


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	var add_brush := editor.find_child("TerrainAddScriptBrush", true, false) as Button
	if not _check(add_brush != null, "Find Add Script Brush in the native Sculpt panel"):
		quit(1)
		return
	add_brush.pressed.emit()
	await _frames(10)
	var brush := terrain.get_node_or_null(^"LandscapeScriptBrush") as CrimsonTerrainScriptBrush
	if not _check(brush != null and brush.owner == EditorInterface.get_edited_scene_root(), "Invoking the dock creates a scene-owned brush node"):
		quit(1)
		return
	var script := GDScript.new()
	script.source_code = PROCEDURAL_SCRIPT
	_check(script.reload() == OK, "An authored tool script can implement the native brush API")
	_check(ResourceSaver.save(script, "res://procedural_fixture.gd") == OK, "The fixture has a normal project script path")
	brush.set_script(ResourceLoader.load("res://procedural_fixture.gd"))
	brush.affects_weights = true
	brush.weight_targets = PackedStringArray(["layer_1"])
	brush.affects_visibility = true
	brush.position.y = 4.0
	await _frames(20)
	var sample := 21 * (terrain.get_height_segments_per_cell() + 1) + 19
	_check(is_equal_approx(terrain.get_heights()[sample], 4.0), "Live procedural layer changes the terrain at the authored sample")
	_check(terrain.get_paint_target_image(&"layer_1").get_pixel(19, 21).r > 0.70, "Procedural weight reaches the composed named material target")
	_check(terrain.is_height_quad_hidden(Vector2i(19, 21)), "Procedural visibility contributes a cut to the same terrain")
	_check(terrain.get_height_edit_layers().size() >= 2, "Procedural data occupies its own edit layer")
	brush.position.y = 6.0
	await _frames(20)
	_check(is_equal_approx(terrain.get_heights()[sample], 6.0), "Moving a brush updates its authored result without accumulating height")
	brush.enabled = false
	await _frames(20)
	_check(is_zero_approx(terrain.get_heights()[sample]), "Disabling the generated layer reveals the unchanged terrain")
	_check(terrain.get_paint_target_image(&"layer_1").get_pixel(19, 21).r == 0.0, "Disabling procedural paint reveals the earlier weights")
	_check(not terrain.is_height_quad_hidden(Vector2i(19, 21)), "Disabling procedural visibility restores collision at the quad")
	brush.enabled = true
	await _frames(20)
	_check(is_equal_approx(terrain.get_heights()[sample], 6.0), "Enabling the brush restores its current height")
	_check(history.undo(), "The editor can Undo adding the brush")
	await _frames(18)
	_check(brush.get_parent() == null and is_zero_approx(terrain.get_heights()[sample]), "Undo removes the node and its generated contribution")
	_check(history.redo(), "The editor can Redo brush placement")
	await _frames(18)
	_check(brush.get_parent() == terrain and is_equal_approx(terrain.get_heights()[sample], 6.0), "Redo restores the node and its generated layer")
	var brush_layer: int = brush.get("_height_layer_id")
	_check(terrain.set_height_edit_layer_visible(brush_layer, false), "Hide the generated edit layer independently of the brush node")
	brush.position.y = 9.0
	await _frames(18)
	_check(is_zero_approx(terrain.get_heights()[sample]), "Moving a brush preserves its manually hidden layer")
	brush.enabled = false
	await _frames(10)
	brush.enabled = true
	await _frames(10)
	_check(is_zero_approx(terrain.get_heights()[sample]), "Toggling the brush preserves its manually hidden layer")
	_check(terrain.set_height_edit_layer_visible(brush_layer, true), "Show the generated edit layer")
	await _frames(18)
	_check(is_equal_approx(terrain.get_heights()[sample], 9.0), "Showing the layer reruns the brush with its current transform")
	_check(terrain.remove_height_edit_layer(brush_layer), "Remove the brush's generated edit layer")
	brush.position.y = 10.0
	await _frames(18)
	_check(terrain.get_height_edit_layers().size() == 1 and is_zero_approx(terrain.get_heights()[sample]),
		"Moving a brush preserves the explicit removal of its layer")
	print("LANDSCAPE_SCRIPT_BRUSH assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)
