extends Node3D
# Builds every shader of the 12 stages, of their smaller forms for 2 Players and of all fighters and Supports once, one
# after the other, so that Godot stores them. Second forms with a model of their own (names/..._1.json) are left out.
# Started by make_ready_shaders.py with a user folder of its own; play_in_godot.py --ready-shaders copies the result to
# a player's folder.
var todo := []
var made := 0
var square := QuadMesh.new()
var row := []
var from := 0
var last := 0
var longest := 0
var failed := false

func _ready() -> void:
	# it was started minimised: open it behind the other windows (a minimised window draws nothing)
	if ClassDB.class_exists("JspGame"):
		var opener = ClassDB.instantiate("JspGame")
		opener.place_quiet(DisplayServer.window_get_native_handle(DisplayServer.WINDOW_HANDLE), 200, 120)
		opener.free()
	elif get_window().mode == Window.MODE_MINIMIZED:
		get_window().mode = Window.MODE_WINDOWED
	var lists = load("res://run_live.gd").new()   # only for its two lists; never in the tree, so no game starts
	var seen := {}
	for n in range(12) + range(100, 112):   # from 100 on the smaller stages of 2 Players
		var at: String = lists.stage_at(n)
		if not FileAccess.file_exists(at + "/scene.json"):
			continue
		var before := todo.size()
		add(lists.stage_texts(at), seen)
		print("%s: %d new shaders" % [at.get_file(), todo.size() - before])
	var men := 0
	var before := todo.size()
	for f in DirAccess.get_files_at("res://names"):
		if f.get_extension() == "json" and not "_" in f:
			men += 1
			add(lists.fighter_texts(f.get_basename()), seen)
	print("%d fighters and Supports: %d new shaders" % [men, todo.size() - before])
	lists.free()
	if failed or todo.is_empty():
		set_process(false)
		push_error("Cannot prepare shaders. Check the converted stages and fighters.")
		get_tree().quit(1)
		return
	var cam := Camera3D.new()
	cam.position.z = 3
	add_child(cam)
	var sun := DirectionalLight3D.new()
	sun.shadow_enabled = true
	add_child(sun)
	from = Time.get_ticks_msec()
	last = from

func add(files: Array, seen: Dictionary) -> void:
	for f in files:
		var p: String = f.simplify_path()
		var text := FileAccess.get_file_as_string(p)
		if text.strip_edges().is_empty():
			push_error("Missing or empty shader file " + p)
			failed = true
		elif not seen.has(text):
			seen[text] = true
			todo.append(p)

func _process(_d: float) -> void:
	var now := Time.get_ticks_msec()
	if made:
		longest = maxi(longest, now - last)
	last = now
	# each stays for a few pictures, so the picture and shadow passes see it
	if row.size() > 3:
		row.pop_front().queue_free()
	if made < todo.size():
		var m := ShaderMaterial.new()
		var shader := load(todo[made]) as Shader
		if shader == null:
			push_error("Could not load shader " + str(todo[made]))
			set_process(false)
			get_tree().quit(1)
			return
		m.shader = shader
		var one := MeshInstance3D.new()
		one.mesh = square
		one.material_override = m
		add_child(one)
		row.append(one)
		made += 1
		if made % 100 == 0:
			print("%d of %d after %.0f s" % [made, todo.size(), (now - from) / 1000.0])
	elif row.is_empty():
		print("done: %d shaders in %.0f s, longest %d ms" % [made, (now - from) / 1000.0, longest])
		get_tree().quit()
	elif row.size() <= 3:
		row.pop_front().queue_free()
