extends SceneTree

const GAMMA := &"crimson/landscape/paint_strength_gamma"
const SIZE_UI_MAX := &"crimson/landscape/brush_size_ui_max"
const SIZE_CLAMP_MAX := &"crimson/landscape/brush_size_clamp_max"
const VERIFY_REOPEN := "--verify-landscape-preferences"
const VERIFY_LEGACY_NOISE := "--verify-legacy-noise-preferences"
const PREFERENCES_FILE := "res://.godot/editor/project_metadata.cfg"
const BRUSH_PATH := "res://preference-brush.tres"
const SCENE_PATH := "res://preference-landscape.tscn"
const CENTER := Vector2i(31, 29)

var checks := 0
var failures := 0
var gui: Control


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	checks += 1
	if not condition:
		failures += 1
		printerr("FAIL landscape_preferences / " + message)
	return condition


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func control(node_name: String) -> Control:
	return gui.find_child(node_name, true, false) as Control


func run() -> void:
	await frames(28)
	gui = EditorInterface.get_base_control()
	var args := OS.get_cmdline_user_args()
	if VERIFY_REOPEN in args:
		verify_reopened_controls()
		print("LANDSCAPE_PREFERENCES_REOPEN checks=%d failures=%d" % [checks, failures])
	elif VERIFY_LEGACY_NOISE in args:
		check_noise_controls(1, 73.28125, "Both panels recover legacy Paint-only mode and scale")
		check_smooth_flatten_controls(1, 11, true, 0.6375, "Both panels recover legacy Paint-only Smooth and Flatten settings")
		check(is_equal_approx((control("TerrainHydroDetailScaleNormalized") as SpinBox).value, 0.005),
			"A legacy Hydraulic value of 0.5 percent restores as 0.005")
		check_flatten_numeric_preferences(-237.5, 425.0, 0.375, "Legacy Flatten metres and percentage convert to stock Landscape numeric units")
		check_shared_textured_brush(2, 67.0, 18.5, "Legacy Paint-only texture and Pattern repeat survive, while Sculpt's authored rotation wins")
		print("LANDSCAPE_PREFERENCES_LEGACY_NOISE checks=%d failures=%d" % [checks, failures])
	else:
		await test_native_controls()
		print("LANDSCAPE_PREFERENCES checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)


func create_fixture() -> bool:
	var stage := Node3D.new()
	root.add_child(stage)
	var terrain := CrimsonTerrain.new()
	terrain.name = "Terrain"
	terrain.water_enabled = false
	terrain.storage_path = "res://preference-landscape-data"
	terrain.sculpt_resolution = 63
	stage.add_child(terrain)
	terrain.owner = stage
	terrain.set_paint_layer_material(1, LegacySpecularMaterial3D.new())
	var scene := PackedScene.new()
	var saved := terrain.create_flat(Vector2i.ONE, 63, 63) and terrain.save_terrain() == OK
	saved = saved and scene.pack(stage) == OK and ResourceSaver.save(scene, SCENE_PATH) == OK
	stage.free()
	return saved


func apply_paint(surface: Control, point: Vector2, shift := false) -> void:
	for down: bool in [true, false]:
		var event := InputEventMouseButton.new()
		event.button_index = MOUSE_BUTTON_LEFT
		event.pressed = down
		event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
		event.position = point
		event.global_position = surface.get_global_rect().position + point
		event.shift_pressed = shift
		surface.gui_input.emit(event)


func painted_weight(terrain: CrimsonTerrain) -> int:
	var map := terrain.get_paint_target_image(&"layer_1")
	return map.get_data()[CENTER.y * map.get_width() + CENTER.x]


func test_native_controls() -> void:
	check(ProjectSettings.has_setting(GAMMA) and is_equal_approx(ProjectSettings.get_setting(GAMMA, 0.0), 2.2), "Project Settings exposes the stock 2.2 gamma")
	check(ProjectSettings.get_setting(SIZE_UI_MAX, 0.0) == 8192.0 and ProjectSettings.get_setting(SIZE_CLAMP_MAX, 0.0) == 65536.0, "Project Settings exposes separate stock slider and typed brush limits")
	var gamma_range := ""
	for property in ProjectSettings.get_property_list():
		if property.name == GAMMA:
			gamma_range = property.hint_string
	check(gamma_range == "0,10,0.01", "The Project Settings control exposes the supported exponent range")
	if not check(create_fixture(), "Save an isolated landscape with a paint target"):
		return
	EditorInterface.open_scene_from_path(SCENE_PATH)
	await frames(30)
	var stage := EditorInterface.get_edited_scene_root()
	var terrain := stage.get_node_or_null(^"Terrain") as CrimsonTerrain if stage != null else null
	if not check(terrain != null, "Find the native landscape in the saved scene"):
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(18)
	var tabs := control("TerrainAuthoringTabs") as TabContainer
	var edit := control("EditTerrain") as Button
	var layer := control("TerrainPaintPalette") as ItemList
	var paint_radius := control("TerrainPaintRadius") as SpinBox
	var paint_strength := control("TerrainPaintStrength") as SpinBox
	if not check(tabs != null and edit != null and layer != null and paint_radius != null and paint_strength != null, "Find the native Paint controls"):
		return
	check(is_equal_approx(paint_strength.value, 0.3) and is_equal_approx(paint_radius.value, 2048), "New editor projects use the stock Paint strength and size")
	check(paint_radius.max_value == 65536.0, "The native Paint numeric field has the stock typed limit")
	tabs.current_tab = tabs.get_tab_idx_from_control(tabs.get_node("Surface") as Control)
	edit.button_pressed = true
	check(pick_paint_target(layer, &"layer_1"), "Select Layer 1 in the target list")
	paint_radius.value = 400.0
	await frames(6)
	var view := EditorInterface.get_editor_viewport_3d(0)
	var camera := view.get_camera_3d()
	var container := view.get_parent()
	var input := container.get_parent().get_child(container.get_index() + 1) as Control
	var at := terrain.to_global(Vector3(CENTER.x, 0, CENTER.y))
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 60.0
	camera.global_position = at + Vector3.UP * 100.0
	camera.look_at(at, Vector3.FORWARD)
	var pixel := camera.unproject_position(at)
	apply_paint(input, pixel)
	check(painted_weight(terrain) == roundi(pow(0.3, 2.2) * 255.0), "A real Paint stroke uses the stock strength curve")
	apply_paint(input, pixel, true)
	check(painted_weight(terrain) == 0, "Shift restores the test sample before changing gamma")
	ProjectSettings.set_setting(GAMMA, 1.0)
	ProjectSettings.set_setting(SIZE_UI_MAX, 1200.0)
	ProjectSettings.set_setting(SIZE_CLAMP_MAX, 2500.0)
	apply_paint(input, pixel)
	check(painted_weight(terrain) == roundi(0.3 * 255.0), "The next Paint stroke uses the project override")
	check(ProjectSettings.save() == OK, "Save the paint override as a project setting")
	edit.button_pressed = false
	await test_map_scope(stage, terrain)
	await test_shared_noise_controls()
	await test_shared_smooth_flatten_controls()
	await write_tool_preferences()


func test_map_scope(stage: Node, terrain: CrimsonTerrain) -> void:
	var loaded := control("TerrainMapLoadedOnly") as CheckBox
	if not check(loaded != null and not loaded.visible, "Standalone landscapes keep the loaded-only option hidden"):
		return
	var streamer := StreamingWorld.new()
	stage.add_child(streamer)
	terrain.reparent(streamer)
	EditorInterface.get_selection().clear()
	await frames(3)
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	await frames(8)
	check(loaded.visible and loaded.button_pressed, "StreamingWorld Import / Export defaults to loaded components only")
	terrain.reparent(stage)
	streamer.free()


func select_tool_option(option: OptionButton, id: int) -> void:
	var index := option.get_item_index(id)
	option.select(index)
	option.item_selected.emit(index)


func check_noise_controls(expected_mode: int, expected_scale: float, description: String) -> void:
	var sculpt_mode := control("TerrainNoiseDirection") as OptionButton
	var paint_mode := control("TerrainPaintNoiseDirection") as OptionButton
	var sculpt_scale := control("TerrainNoiseWavelength") as SpinBox
	var paint_scale := control("TerrainPaintNoiseWavelength") as SpinBox
	if sculpt_mode == null or paint_mode == null or sculpt_scale == null or paint_scale == null:
		check(false, "Find the native Sculpt and Paint Noise controls")
		return
	check(sculpt_mode.get_selected_id() == expected_mode and paint_mode.get_selected_id() == expected_mode
		and is_equal_approx(sculpt_scale.value, expected_scale) and is_equal_approx(paint_scale.value, expected_scale),
		"%s (Sculpt %d / %s, Paint %d / %s)" % [description,
			sculpt_mode.get_selected_id(), sculpt_scale.value, paint_mode.get_selected_id(), paint_scale.value])


func test_shared_noise_controls() -> void:
	var sculpt := control("TerrainModeSculpt") as Button
	var paint := control("TerrainModePaint") as Button
	var sculpt_tools := control("TerrainSculptTools")
	var paint_tool := control("TerrainPaintTool") as OptionButton
	var sculpt_mode := control("TerrainNoiseDirection") as OptionButton
	var paint_mode := control("TerrainPaintNoiseDirection") as OptionButton
	var sculpt_scale := control("TerrainNoiseWavelength") as SpinBox
	var paint_scale := control("TerrainPaintNoiseWavelength") as SpinBox
	var sculpt_slider := control("TerrainNoiseWavelengthSlider") as Slider
	var paint_slider := control("TerrainPaintNoiseWavelengthSlider") as Slider
	var noise_tool: Button
	if sculpt_tools != null:
		for node in sculpt_tools.get_children():
			if node is Button and node.text == "Noise":
				noise_tool = node
				break
	if not check(sculpt != null and paint != null and noise_tool != null and paint_tool != null
			and sculpt_mode != null and paint_mode != null and sculpt_scale != null and paint_scale != null
			and sculpt_slider != null and paint_slider != null, "Find the native Noise tools and both sample-space sliders"):
		return
	check_noise_controls(0, 128.0, "Fresh projects open both Noise tools in Both at scale 128")
	sculpt.pressed.emit()
	noise_tool.pressed.emit()
	select_tool_option(sculpt_mode, 1)
	sculpt_scale.value = 47.5625
	paint.pressed.emit()
	select_tool_option(paint_tool, 3)
	await frames(3)
	check_noise_controls(1, 47.5625, "Paint receives the Sculpt mode and typed sample scale")
	check(is_equal_approx(sculpt_slider.value, paint_slider.value), "The sliders agree after switching to Paint")
	paint_slider.value = 0.0
	check_noise_controls(1, 1.1, "The shared Noise slider starts at 1.1 samples")
	paint_slider.value = 1.0
	check_noise_controls(1, 256.0, "The shared Noise slider ends at 256 samples")
	paint_scale.value = 600.0
	check_noise_controls(1, 512.0, "Typed Noise scales cap at 512 samples")
	paint_scale.value = 0.5
	check_noise_controls(1, 1.0, "Typed Noise scales may go down to one sample")
	select_tool_option(paint_mode, 2)
	paint_scale.value = 198.4125
	sculpt.pressed.emit()
	noise_tool.pressed.emit()
	await frames(3)
	check_noise_controls(2, 198.4125, "Sculpt receives the Paint mode and precise sample scale")
	check(is_equal_approx(sculpt_slider.value, paint_slider.value), "The sliders agree after switching back to Sculpt")


func check_smooth_flatten_controls(mode: int, kernel: int, detail: bool, detail_scale: float, description: String) -> void:
	for prefix in ["Sculpt", "Paint"]:
		var is_sculpt: bool = prefix == "Sculpt"
		var direction := control("TerrainFlattenMode" if is_sculpt else "TerrainPaintFlattenMode") as OptionButton
		var radius := control("TerrainSmoothFilterRadius" if is_sculpt else "TerrainPaintFilterKernel") as SpinBox
		var use_detail := control("TerrainSmoothDetailEnabled" if is_sculpt else "TerrainPaintDetailSmoothing") as CheckBox
		var scale := control("TerrainSmoothDetail" if is_sculpt else "TerrainPaintDetailScale") as SpinBox
		if not check(direction != null and radius != null and use_detail != null and scale != null,
				"Find shared Smooth and Flatten controls in " + prefix):
			continue
		check(direction.get_selected_id() == mode and radius.value == kernel
			and use_detail.button_pressed == detail and is_equal_approx(scale.value, detail_scale),
			"%s (%s mode=%d, kernel=%s, detail=%s, scale=%s)" % [description, prefix,
				direction.get_selected_id(), radius.value, use_detail.button_pressed, scale.value])


func test_shared_smooth_flatten_controls() -> void:
	var sculpt := control("TerrainModeSculpt") as Button
	var paint := control("TerrainModePaint") as Button
	var sculpt_tools := control("TerrainSculptTools")
	var paint_tool := control("TerrainPaintTool") as OptionButton
	var sculpt_flatten := control("TerrainFlattenMode") as OptionButton
	var paint_flatten := control("TerrainPaintFlattenMode") as OptionButton
	var sculpt_kernel := control("TerrainSmoothFilterRadius") as SpinBox
	var paint_kernel := control("TerrainPaintFilterKernel") as SpinBox
	var sculpt_slider := control("TerrainSmoothFilterRadiusSlider") as Slider
	var paint_slider := control("TerrainPaintFilterKernelSlider") as Slider
	var sculpt_detail := control("TerrainSmoothDetailEnabled") as CheckBox
	var paint_detail := control("TerrainPaintDetailSmoothing") as CheckBox
	var sculpt_scale := control("TerrainSmoothDetail") as SpinBox
	var paint_scale := control("TerrainPaintDetailScale") as SpinBox
	var sculpt_scale_slider := control("TerrainSmoothDetailSlider") as Slider
	var paint_scale_slider := control("TerrainPaintDetailScaleSlider") as Slider
	var smooth_tool: Button
	var flatten_tool: Button
	for button in sculpt_tools.get_children():
		if button is Button and button.text == "Smooth":
			smooth_tool = button
		if button is Button and button.text == "Flatten":
			flatten_tool = button
	if not check(smooth_tool != null and flatten_tool != null and sculpt_slider != null and paint_slider != null
			and sculpt_scale_slider != null and paint_scale_slider != null, "Find both native Sculpt tools and paired Smooth sliders"):
		return
	check_smooth_flatten_controls(0, 4, false, 0.3, "Fresh projects use shared stock Smooth and Flatten defaults")
	sculpt.pressed.emit()
	smooth_tool.pressed.emit()
	await frames(2)
	check(sculpt_scale.is_visible_in_tree() and not sculpt_scale.editable and not sculpt_scale_slider.editable
		and sculpt_slider.is_visible_in_tree(), "Smooth shows its kernel and keeps the inactive detail scale disabled")
	sculpt_detail.button_pressed = true
	sculpt_kernel.value = 12
	sculpt_scale.value = 0.4425
	check(sculpt_scale.editable and sculpt_slider.is_visible_in_tree(), "Enabling Detail Smooth keeps the kernel visible")
	flatten_tool.pressed.emit()
	select_tool_option(sculpt_flatten, 3)
	paint.pressed.emit()
	select_tool_option(paint_tool, 1)
	await frames(2)
	check_smooth_flatten_controls(3, 12, true, 0.4425, "Paint receives Sculpt's settings after switching modes")
	check(paint_scale.editable and paint_scale_slider.editable and paint_slider.is_visible_in_tree(),
		"Paint exposes the enabled detail scale and the same kernel controls")
	paint_slider.value = 0.0
	check(sculpt_kernel.value == 1 and paint_kernel.value == 1, "Both filter sliders start at one sample")
	sculpt_slider.value = 1.0
	check(sculpt_kernel.value == 7 and paint_kernel.value == 7, "Both filter sliders end at seven samples")
	paint_kernel.value = 100
	check(sculpt_kernel.value == 31 and paint_kernel.value == 31, "Typed kernel sizes cap at 31 samples")
	paint_scale.value = 1.0
	check(sculpt_scale.value == 0.99 and paint_scale.value == 0.99, "Detail Scale stays normalized and caps at 0.99")
	paint_scale_slider.value = 0.0
	check(sculpt_scale.value == 0.0 and paint_scale.value == 0.0, "Shared Detail Scale slider starts at zero")
	sculpt_scale_slider.value = 0.5
	check(is_equal_approx(sculpt_scale.value, 0.495) and is_equal_approx(paint_scale_slider.value, 0.5),
		"Dragging either Detail Scale slider synchronizes its normalized value and the other slider")
	paint_scale_slider.value = 1.0
	check(sculpt_scale.value == 0.99 and paint_scale.value == 0.99, "Shared Detail Scale slider ends at 0.99")
	paint_detail.button_pressed = false
	check(not sculpt_detail.button_pressed and not paint_scale.editable and not paint_scale_slider.editable and not sculpt_scale_slider.editable,
		"Disabling Paint Detail Smooth disables both normalized fields and sliders")
	paint_detail.button_pressed = true
	paint_kernel.value = 19
	paint_scale.value = 0.72875
	select_tool_option(paint_tool, 2)
	check(paint_flatten.get_item_text(3) == "Interval" and paint_flatten.get_item_id(3) == 4
		and paint_flatten.get_item_text(4) == "Terrace" and paint_flatten.get_item_id(4) == 3,
		"Weightmap Flatten uses stock option order and retains each existing mode ID")
	select_tool_option(paint_flatten, 4)
	sculpt.pressed.emit()
	flatten_tool.pressed.emit()
	await frames(2)
	check_smooth_flatten_controls(4, 19, true, 0.72875, "Sculpt receives Paint's settings after switching modes")


func write_tool_preferences() -> void:
	(control("TerrainBrushStrength") as SpinBox).value = 0.57
	(control("TerrainBrushRadius") as SpinBox).value = 725.0
	(control("TerrainSculptFalloff") as SpinBox).value = 0.32
	(control("TerrainPaintStrength") as SpinBox).value = 0.23
	(control("TerrainPaintRadius") as SpinBox).value = 406.0
	(control("TerrainSculptClay") as CheckBox).button_pressed = true
	(control("TerrainPaintApplyWithoutMoving") as CheckBox).button_pressed = true
	(control("TerrainHydroDetailScaleNormalized") as SpinBox).value = 0.7345
	(control("TerrainFlattenTarget") as SpinBox).value = -125.25
	(control("TerrainTerraceInterval") as SpinBox).value = 237.5
	(control("TerrainTerraceSmoothness") as SpinBox).value = 0.4375
	(control("TerrainComponentBrushSize") as SpinBox).value = 5
	(control("TerrainSculptComponentIncludeBorder") as CheckBox).button_pressed = false
	(control("TerrainCellsX") as SpinBox).value = 12
	var texture := ImageTexture.create_from_image(Image.create_empty(2, 2, false, Image.FORMAT_RGBA8))
	if not check(ResourceSaver.save(texture, BRUSH_PATH) == OK, "Save the reusable alpha brush resource"):
		return
	var picker := control("TerrainPaintBrushTexture") as EditorResourcePicker
	var sculpt_picker := control("TerrainSculptBrushTexture") as EditorResourcePicker
	picker.edited_resource = load(BRUSH_PATH)
	picker.resource_changed.emit(picker.edited_resource)
	check(sculpt_picker.edited_resource == picker.edited_resource, "A Paint brush texture edit immediately reaches Sculpt")
	select_tool_option(control("TerrainSculptBrushTextureChannel") as OptionButton, 1)
	(control("TerrainPaintBrushRotation") as SpinBox).value = 44.0
	(control("TerrainSculptBrushAutoRotate") as CheckBox).button_pressed = false
	(control("TerrainPaintBrushUseWorldSpace") as CheckBox).button_pressed = true
	(control("TerrainPaintBrushPatternSize") as SpinBox).value = 20.25
	check_shared_textured_brush(1, 44.0, 20.25, "Alpha and world Pattern values mirror changes from both authoring modes")
	root.propagate_notification(Node.NOTIFICATION_APPLICATION_FOCUS_OUT)
	await frames(2)
	var metadata: Dictionary = EditorInterface.get_editor_settings().get_project_metadata("crimson_landscape", "tool_preferences", {})
	check(metadata.get("TerrainSculptBrushTexture") == BRUSH_PATH and not metadata.has("TerrainCellsX"), "Per-project tool preferences store only the brush resource path and leave the New form unstaged")
	check(metadata.get("shared_textured_brush") == true and metadata.get("TerrainSculptBrushTextureChannel") == 1
		and metadata.get("TerrainSculptBrushRotation") == 44.0 and not metadata.has("TerrainPaintBrushTexture")
		and not metadata.has("TerrainPaintBrushTextureChannel") and not metadata.has("TerrainPaintBrushRotation"),
		"Shared Alpha and Pattern settings persist once, under the canonical settings")
	check(metadata.get("TerrainNoiseDirection") == 2 and is_equal_approx(float(metadata.get("TerrainNoiseWavelength", 0.0)), 198.4125)
		and not metadata.has("TerrainPaintNoiseDirection") and not metadata.has("TerrainPaintNoiseWavelength"),
		"Persist one canonical pair for both Noise tools")
	check(metadata.get("TerrainFlattenMode") == 4 and metadata.get("TerrainSmoothFilterRadius") == 19
		and metadata.get("TerrainSmoothDetailEnabled") == true and is_equal_approx(float(metadata.get("TerrainSmoothDetail", 0.0)), 0.72875)
		and not metadata.has("TerrainPaintFlattenMode") and not metadata.has("TerrainPaintFilterKernel")
		and not metadata.has("TerrainPaintDetailSmoothing") and not metadata.has("TerrainPaintDetailScale"),
		"Persist one canonical setting for each shared Flatten and Smooth control")
	check(is_equal_approx(float(metadata.get("TerrainHydroDetailScaleNormalized", 0.0)), 0.7345)
		and not metadata.has("TerrainHydroDetailScale"), "Save Hydraulic detail scale in normalized units")
	check(metadata.get("flatten_numeric_units") == true and metadata.get("TerrainFlattenTarget") == -125.25
		and metadata.get("TerrainTerraceInterval") == 237.5 and metadata.get("TerrainTerraceSmoothness") == 0.4375,
		"Current Flatten settings persist in Landscape units with a migration marker")
	reopen_editor(VERIFY_REOPEN, "LANDSCAPE_PREFERENCES_REOPEN")

	var preferences := ConfigFile.new()
	if not check(preferences.load(PREFERENCES_FILE) == OK, "Open the isolated project's saved preferences for migration testing"):
		return
	metadata.erase("TerrainNoiseDirection")
	metadata.erase("TerrainNoiseWavelength")
	metadata["TerrainPaintNoiseDirection"] = 1
	metadata["TerrainPaintNoiseWavelength"] = 73.28125
	metadata.erase("TerrainFlattenMode")
	metadata.erase("TerrainSmoothFilterRadius")
	metadata.erase("TerrainSmoothDetailEnabled")
	metadata.erase("TerrainSmoothDetail")
	metadata["TerrainPaintFlattenMode"] = 1
	metadata["TerrainPaintFilterKernel"] = 11
	metadata["TerrainPaintDetailSmoothing"] = true
	metadata["TerrainPaintDetailScale"] = 0.6375
	metadata.erase("TerrainHydroDetailScaleNormalized")
	metadata["TerrainHydroDetailScale"] = 0.5
	metadata.erase("flatten_numeric_units")
	metadata["TerrainFlattenTarget"] = -2.375
	metadata["TerrainTerraceInterval"] = 4.25
	metadata["TerrainTerraceSmoothness"] = 37.5
	metadata.erase("shared_textured_brush")
	metadata["TerrainSculptBrushTexture"] = ""
	metadata["TerrainPaintBrushTexture"] = BRUSH_PATH
	metadata["TerrainSculptBrushTextureChannel"] = 0
	metadata["TerrainPaintBrushTextureChannel"] = 2
	metadata["TerrainSculptBrushRotation"] = 67.0
	metadata["TerrainPaintBrushRotation"] = 21.0
	metadata["TerrainSculptBrushPatternSize"] = 32.0
	metadata["TerrainPaintBrushPatternSize"] = 18.5
	metadata["TerrainSculptBrushAutoRotate"] = true
	metadata["TerrainPaintBrushAutoRotate"] = false
	metadata["TerrainSculptBrushUseWorldSpace"] = false
	metadata["TerrainPaintBrushUseWorldSpace"] = true
	preferences.set_value("crimson_landscape", "tool_preferences", metadata)
	if check(preferences.save(PREFERENCES_FILE) == OK, "Write legacy shared settings and former Hydraulic and Flatten units"):
		reopen_editor(VERIFY_LEGACY_NOISE, "LANDSCAPE_PREFERENCES_LEGACY_NOISE")


func reopen_editor(argument: String, summary: String) -> void:
	var log_path := "res://landscape-preferences-" + argument.trim_prefix("--") + ".log"
	var arguments := ["--headless", "--fixed-fps", "60", "--quit-after", "180", "--editor", "--path", ProjectSettings.globalize_path("res://"),
		"--script", get_script().resource_path, "--log-file", ProjectSettings.globalize_path(log_path), "--", argument]
	var output: Array = []
	var exit_code := OS.execute(OS.get_executable_path(), arguments, output, true)
	var reopen_log := FileAccess.get_file_as_string(log_path)
	if not check(exit_code == 0 and reopen_log.contains(summary + " checks=") and not reopen_log.contains("ERROR:"),
			"Cold editor process restores preferences for " + argument):
		printerr(reopen_log)
	else:
		for line in reopen_log.split("\n"):
			if line.begins_with(summary + " checks="):
				print(line)


func check_flatten_numeric_preferences(target: float, interval: float, smoothness: float, description: String) -> void:
	check(is_equal_approx((control("TerrainFlattenTarget") as SpinBox).value, target)
		and is_equal_approx((control("TerrainTerraceInterval") as SpinBox).value, interval)
		and is_equal_approx((control("TerrainTerraceSmoothness") as SpinBox).value, smoothness), description)


func check_shared_textured_brush(channel: int, rotation: float, repeat_size: float, description: String) -> void:
	for prefix in ["TerrainSculptBrush", "TerrainPaintBrush"]:
		var texture := (control(prefix + "Texture") as EditorResourcePicker).edited_resource
		check(texture != null and texture.resource_path == BRUSH_PATH
			and (control(prefix + "TextureChannel") as OptionButton).get_selected_id() == channel
			and (control(prefix + "Rotation") as SpinBox).value == rotation
			and (control(prefix + "PatternSize") as SpinBox).value == repeat_size
			and not (control(prefix + "AutoRotate") as CheckBox).button_pressed
			and (control(prefix + "UseWorldSpace") as CheckBox).button_pressed,
			description + " (" + prefix + ")")


func verify_reopened_controls() -> void:
	check(is_equal_approx(ProjectSettings.get_setting(GAMMA, 0.0), 1.0), "The project file preserves the exponent across editor processes")
	check(is_equal_approx((control("TerrainBrushStrength") as SpinBox).value, 0.57), "Sculpt strength is restored")
	check(is_equal_approx((control("TerrainBrushRadius") as SpinBox).value, 725.0), "Sculpt size is restored in UI units")
	check(is_equal_approx((control("TerrainPaintVisibilityRadius") as SpinBox).value, 725.0)
		and is_equal_approx((control("TerrainPaintVisibilityFalloff") as SpinBox).value, 0.32), "Paint Visibility keeps the shared Sculpt size and falloff")
	check(is_equal_approx((control("TerrainPaintStrength") as SpinBox).value, 0.23), "Paint strength is restored independently")
	check(is_equal_approx((control("TerrainPaintRadius") as SpinBox).value, 406.0), "Paint size is restored independently")
	check((control("TerrainSculptClay") as CheckBox).button_pressed and (control("TerrainPaintApplyWithoutMoving") as CheckBox).button_pressed, "Bool tool preferences are restored")
	check_smooth_flatten_controls(4, 19, true, 0.72875, "Both panels restore the last shared Smooth and Flatten settings")
	check(is_equal_approx((control("TerrainHydroDetailScaleNormalized") as SpinBox).value, 0.7345),
		"Hydraulic detail scale retains its exact normalized value across editor processes")
	check_flatten_numeric_preferences(-125.25, 237.5, 0.4375, "Saved Flatten values reopen without a second unit conversion")
	check_noise_controls(2, 198.4125, "Both Noise tools restore the last selected mode and sample scale")
	check((control("TerrainComponentBrushSize") as SpinBox).value == 5 and (control("TerrainPaintComponentBrushSize") as SpinBox).value == 5, "Component size is shared consistently across tools")
	check(not (control("TerrainSculptComponentIncludeBorder") as CheckBox).button_pressed and not (control("TerrainPaintComponentIncludeBorder") as CheckBox).button_pressed, "The shared border policy is restored in both tools")
	check_shared_textured_brush(1, 44.0, 20.25, "Both tabs restore the shared Alpha and Pattern settings on reopen")
	check((control("TerrainCellsX") as SpinBox).value == 8 and (control("TerrainSectionSize") as OptionButton).get_selected_id() == 63, "New Landscape still opens with stock component count and section size")
	var radius := control("TerrainPaintRadius") as SpinBox
	var slider := control("TerrainPaintRadiusSlider") as Slider
	var expected_slider := 1.0 - pow(1.0 - inverse_lerp(1.0, 1200.0, 406.0), 3.0)
	check(absf(slider.value - expected_slider) < 0.001, "The restored slider position matches the restored value and configured range")
	slider.value = 1.0
	check(radius.value == 1200.0, "The actual brush slider uses the project slider limit")
	radius.value = 6000.0
	check(radius.value == 2500.0, "Typed brush size uses its separate project clamp")


func pick_paint_target(palette: ItemList, target: StringName) -> bool:
	for row in palette.item_count:
		if StringName(palette.get_item_metadata(row)) == target:
			palette.select(row)
			palette.item_selected.emit(row)
			return true
	return false
