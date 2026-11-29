extends RefCounted


class FixtureBrush extends CrimsonTerrainScriptBrush:
	var calls := 0
	var last_kind := &""
	var last_target := &""
	var output := &"valid"

	func _render_landscape_layer(target_type: StringName, weight_target: StringName, combined: Image) -> Image:
		calls += 1
		last_kind = target_type
		last_target = weight_target
		if output == &"invalid":
			return Image.create(1, 1, false, combined.get_format())
		combined.set_pixel(0, 0, Color(0.75, 0, 0))
		return null if output == &"null" else combined


func run(tests) -> void:
	for enabled: bool in [true, false]:
		for target: StringName in [&"height", &"weight", &"visibility", &"unknown"]:
			for output: StringName in [&"valid", &"null", &"invalid"]:
				tests.run_case("%s output %s enabled %s" % [target, output, enabled], _test_output.bind(tests, target, output, enabled))
	tests.run_case("named weight routing and update signal lifecycle", _test_signals.bind(tests))
	tests.run_case("native Script Brush round-trips target configuration", _test_storage.bind(tests))


func _test_output(tests, target: StringName, output: StringName, enabled: bool) -> void:
	var brush := FixtureBrush.new()
	brush.enabled = enabled
	brush.affects_height = true
	brush.affects_weights = true
	brush.affects_visibility = true
	brush.weight_targets = PackedStringArray(["mud", "road"])
	brush.output = output
	var map := Image.create(3, 2, false, Image.FORMAT_RF if target == &"height" else Image.FORMAT_L8)
	map.fill(Color(0.125, 0, 0))
	var original := map.get_data()
	var current_errors := Engine.print_error_messages
	if output == &"invalid":
		Engine.print_error_messages = false
	var result := brush.render_landscape_layer(target, &"road", map)
	Engine.print_error_messages = current_errors
	var targeted := enabled and target != &"unknown"
	tests.check(brush.calls == (1 if targeted else 0), "the active requested target alone invokes the script")
	tests.check(map.get_data() == original, "brush edits never alter the accumulated input map")
	tests.check(result != null and result.get_size() == map.get_size() and result.get_format() == map.get_format(), "the result preserves target dimensions and format")
	if targeted and output == &"valid":
		tests.check(result != map and absf(result.get_pixel(0, 0).r - 0.75) <= 1.0 / 255.0, "valid output becomes the composite map")
		tests.check(brush.last_kind == target and brush.last_target == &"road", "the script receives the exact terrain target")
	else:
		tests.check(result == map, "inapplicable or rejected output retains the previous map")
	brush.free()


func _test_signals(tests) -> void:
	var brush := FixtureBrush.new()
	var events := [0]
	brush.landscape_update_requested.connect(func(): events[0] += 1)
	brush.affects_weights = true
	brush.weight_targets = PackedStringArray(["road"])
	brush.weight_targets = PackedStringArray(["road"])
	tests.check(events[0] == 2, "only real property edits request recomposition")
	tests.check(brush.can_render_target(&"weight", &"road"), "an included named weight participates")
	tests.check(not brush.can_render_target(&"weight", &"sand"), "other weights remain unaffected")
	brush.request_landscape_update()
	tests.check(events[0] == 3, "brush scripts can explicitly request recomposition")
	brush.free()


func _test_storage(tests) -> void:
	var brush := CrimsonTerrainScriptBrush.new()
	brush.enabled = false
	brush.affects_height = false
	brush.affects_weights = true
	brush.affects_visibility = true
	brush.weight_targets = PackedStringArray(["rock", "soil"])
	var packed := PackedScene.new()
	tests.check(packed.pack(brush) == OK, "native brush settings serialize as a scene node")
	var restored := packed.instantiate() as CrimsonTerrainScriptBrush
	tests.check(restored != null and not restored.enabled and not restored.affects_height, "disabled brush keeps height settings")
	if restored != null:
		tests.check(restored.affects_weights and restored.affects_visibility and restored.weight_targets == brush.weight_targets, "the palette and visibility target persist")
		restored.free()
	brush.free()
