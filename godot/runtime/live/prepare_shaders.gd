# Builds the shaders of all stages and fighters ahead, so that a match finds them ready. Godot keeps the translated
# texts in its shader_cache and the graphics driver keeps its own part, so this is needed once per card, driver, Godot
# version and set of converted files.
# Two ways:
# 1. first(), in the game's window before the game starts: progress bar, time left, Skip. Only what every match can
#    need (the fighters), or the stages too.
# 2. The scene prepare_shaders.tscn as a process of its own (start_rest()): the rest, slowly, beside the menus. It
#    stops for a loading screen and a match (the pause file) and ends with the game.
# What is done is noted in user://shaders_made.json every few pictures, at the end and at a skip, so a crash repeats
# only the last few.
extends Node3D

const NOTES := "user://shaders_made.json"
const CACHE_MARK := "user://shader_cache/.jsp_prepared"
const ROW := 20   # new shaders a picture with a screen; the more, the longer Skip takes to answer

var todo := []   # [path, stamp]
var total := 0
var failed := 0
var made := {}
var key := ""
var ui: Control
var bar: ProgressBar
var line: Label
var from := 0
var worn := []   # [node, pictures left]
var waiting := []   # [path, stamp, pictures left]
var square := QuadMesh.new()
var skip := false
var on := false
var saving := false   # low processor mode as it was before
var drawn := 0
var row := ROW
var back := false   # this is the process beside the game
var pause_file := ""
var game_pid := 0
var lib: Node   # the game library, for what Godot cannot do itself
var look_at := 0
var lists: Object   # run_live.gd, for fighter_texts() and stage_texts()

## size and time of a file: a changed one is built again
static func mark(path: String) -> String:
	var f := FileAccess.open(path, FileAccess.READ)
	return "%d-%d" % [f.get_length(), FileAccess.get_modified_time(path)] if f else ""

## the shader files still to build: the fighters' first, then stage by stage
func read(from_lists: Object, stages: bool) -> int:
	lists = from_lists
	var d := OS.get_video_adapter_driver_info()
	key = "%s | %s | %s" % [RenderingServer.get_video_adapter_name(), " ".join(d), Engine.get_version_info().hash]
	# Godot can recreate an empty cache folder before this scene starts.
	var n = null
	if FileAccess.file_exists(CACHE_MARK) and FileAccess.file_exists(NOTES):
		n = JSON.parse_string(FileAccess.get_file_as_string(NOTES))
	made = n.made if n is Dictionary and n.get("key") == key and n.get("made") is Dictionary else {}
	failed = 0
	var files := {}
	for f in DirAccess.get_files_at("res://names"):
		if f.get_extension() == "json":
			for g in lists.fighter_texts(f.get_basename()):
				files[g.simplify_path()] = true
	if stages:
		for s in 100:
			if FileAccess.file_exists("res://stage%02d/scene.json" % s):
				for g in lists.stage_texts("res://stage%02d" % s):
					files[g.simplify_path()] = true
	todo = []
	for f: String in files:
		var m := mark(f)
		if m == "" or m.begins_with("0-"):
			made.erase(f)
			push_warning("Missing or empty shader " + f)
		elif made.get(f) != m:
			todo.append([f, m])
	total = todo.size()
	return total

func note() -> void:
	var f := FileAccess.open(NOTES + ".new", FileAccess.WRITE)
	if f == null:
		return
	f.store_string(JSON.stringify({"key": key, "made": made}))
	f.close()
	if DirAccess.rename_absolute(NOTES + ".new", NOTES) != OK:
		return
	if not FileAccess.file_exists(CACHE_MARK) and DirAccess.dir_exists_absolute("user://shader_cache"):
		var mark_file := FileAccess.open(CACHE_MARK, FileAccess.WRITE)
		if mark_file:
			mark_file.close()

func set_up() -> void:
	var cam := Camera3D.new()
	cam.position.z = 3
	add_child(cam)
	cam.make_current()
	var sun := DirectionalLight3D.new()
	sun.shadow_enabled = true
	add_child(sun)
	from = Time.get_ticks_msec()
	saving = OS.low_processor_usage_mode
	# in that mode a picture in which nothing moves is not drawn, and this counts pictures
	OS.low_processor_usage_mode = false
	on = true

func first() -> void:
	var layer := CanvasLayer.new()
	add_child(layer)
	ui = ColorRect.new()
	ui.color = Color(0.05, 0.05, 0.08)
	ui.set_anchors_preset(Control.PRESET_FULL_RECT)
	layer.add_child(ui)
	var box := VBoxContainer.new()
	box.set_anchors_preset(Control.PRESET_CENTER)
	box.grow_horizontal = Control.GROW_DIRECTION_BOTH
	box.grow_vertical = Control.GROW_DIRECTION_BOTH
	var size := get_viewport().get_visible_rect().size
	box.custom_minimum_size.x = size.x * 0.5
	box.add_theme_constant_override("separation", int(size.y / 40))
	ui.add_child(box)
	line = Label.new()
	bar = ProgressBar.new()
	bar.max_value = total
	var button := Button.new()
	button.text = "Skip (Esc): play now, the rest is built while you are in the menus"
	button.pressed.connect(func(): skip = true)
	for c: Control in [line, bar, button]:
		c.add_theme_font_size_override("font_size", maxi(18, int(size.y / 36)))
		box.add_child(c)
	button.size_flags_horizontal = Control.SIZE_SHRINK_CENTER
	show_count()
	await get_tree().process_frame
	await get_tree().process_frame
	set_up()

func show_count() -> void:
	var n := total - todo.size() - waiting.size()
	if back:
		return
	bar.value = n
	var s := (Time.get_ticks_msec() - from) / 1000.0 if from else 0.0
	line.text = "Preparing shaders: %d of %d. This is done once%s" % [n, total,
			"." if n < ROW * 2 else ", about %d s left." % ceili(s / n * (total - n))]
	if failed:
		line.text += "\n%d failed to load. See the log for the files." % failed
	else:
		line.text += "\nWithout it the first match with every fighter has to wait for them."

func _input(e: InputEvent) -> void:
	if ui and (e.is_action_pressed("ui_cancel")
			or (e is InputEventJoypadButton and e.pressed and e.button_index == JOY_BUTTON_B)):
		skip = true

## the game is in a loading screen or a match (run_live.gd, rest())
func paused() -> bool:
	return pause_file != "" and FileAccess.file_exists(pause_file)

func _process(_d: float) -> void:
	if not on:
		return
	if back and Time.get_ticks_msec() > look_at:
		look_at = Time.get_ticks_msec() + 500
		if not lib.process_runs(game_pid):
			finish()
			return
	if skip:
		finish()
		return
	# a minimised window draws nothing, and then the driver's part is not built
	if Engine.get_frames_drawn() == drawn:
		return
	drawn = Engine.get_frames_drawn()
	for w in worn:
		w[1] -= 1
	while not worn.is_empty() and worn[0][1] <= 0:
		worn.pop_front()[0].queue_free()
	var news := false
	for w in waiting:
		w[2] -= 1
	while not waiting.is_empty() and waiting[0][2] <= 0:   # noted once some pictures were drawn with it
		var w: Array = waiting.pop_front()
		made[w[0]] = w[1]
		news = true
	if news:
		if back or waiting.is_empty() or Engine.get_process_frames() % 8 == 0:
			note()
		show_count()
	if back:
		if paused():
			return
		# one row at a time: little of the processor at once, and quick to stop
		if not waiting.is_empty():
			return
	if todo.is_empty():
		if waiting.is_empty() and worn.is_empty():
			finish()
		return
	for i in row:
		if todo.is_empty():
			break
		var t: Array = todo.pop_front()
		var shader := load(t[0]) as Shader
		if shader == null or shader.code.strip_edges().is_empty():
			made.erase(t[0])
			failed += 1
			push_warning("Could not load shader " + str(t[0]))
			show_count()
			continue
		var m := ShaderMaterial.new()
		m.shader = shader
		var one := MeshInstance3D.new()
		one.mesh = square
		one.material_override = m
		add_child(one)
		worn.append([one, 4])
		waiting.append([t[0], t[1], 3])

func finish() -> void:
	on = false
	OS.low_processor_usage_mode = saving
	note()
	for w in worn:
		w[0].queue_free()
	worn = []
	if back:
		await load("res://runtime_play.gd").drain(get_tree(), [])
		get_tree().quit()

## the scene by itself: the rest, beside the game
func _ready() -> void:
	for a in OS.get_cmdline_user_args():
		if a.begins_with("--beside="):
			game_pid = int(a.substr(9))
		if a.begins_with("--pause="):
			pause_file = a.substr(8)
	if game_pid == 0 or get_tree().current_scene != self:
		return
	back = true
	row = 2
	Engine.max_fps = 20
	if not ClassDB.class_exists("JspGame"):
		get_tree().quit(4)
		return
	lib = ClassDB.instantiate("JspGame")
	add_child(lib)
	lib.stay_back()
	lib.place_quiet(DisplayServer.window_get_native_handle(DisplayServer.WINDOW_HANDLE), -9000, -9000)
	get_window().position = Vector2i(-9000, -9000)
	var l: Object = load("res://run_live.gd").new()
	read(l, true)
	l.free()
	set_up()

## starts that process; its window is out of sight and without a taskbar button
static func start_rest(pause: String) -> int:
	var cfg := ProjectSettings.globalize_path("res://override.cfg")
	var had := FileAccess.file_exists(cfg)
	if not had:
		var f := FileAccess.open(cfg, FileAccess.WRITE)
		if f == null:
			return -1
		f.store_string("[display]\n\nwindow/size/mode=1\nwindow/size/no_focus=true\n\n"
				+ "[threading]\n\nworker_pool/max_threads=4\n")
		f.close()
	return OS.create_process(OS.get_executable_path(), ["--path", ProjectSettings.globalize_path("res://"),
			"--audio-driver", "Dummy", "--resolution", "320x180", "res://prepare_shaders.tscn",
			"--", "--beside=%d" % OS.get_process_id(), "--pause=" + pause])
