extends Node3D
# Builds every shader of the 12 stages and of all fighters and Supports once, one after the other, so that Godot stores them.
# Started by make_ready_shaders.py with a user folder of its own; play_in_godot.py --ready-shaders copies the result to a player's folder.
var todo := []
var made := 0
var square := QuadMesh.new()
var row := []
var from := 0
var last := 0
var longest := 0

func _ready() -> void:
	if ClassDB.class_exists("JspGame"):      # it was started minimised: open it behind the other windows (a minimised window draws nothing)
		var opener = ClassDB.instantiate("JspGame")
		opener.place_quiet(DisplayServer.window_get_native_handle(DisplayServer.WINDOW_HANDLE), 200, 120)
		opener.free()
	elif get_window().mode == Window.MODE_MINIMIZED:
		get_window().mode = Window.MODE_WINDOWED
	var lists = load("res://run_live.gd").new()          # only for its two lists; never in the tree, so no game starts
	var seen := {}
	for n in 12:
		if not FileAccess.file_exists("res://stage%02d/scene.json" % n): continue
		var before := todo.size()
		add(lists.stage_texts("res://stage%02d" % n), seen)
		print("stage %02d: %d new shaders" % [n, todo.size() - before])
	var men := 0
	var before := todo.size()
	for f in DirAccess.get_files_at("res://names"):
		if f.get_extension() == "json" and not "_" in f:
			men += 1
			add(lists.fighter_texts(f.get_basename()), seen)
	print("%d fighters and Supports: %d new shaders" % [men, todo.size() - before])
	lists.free()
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
		if text != "" and not seen.has(text):
			seen[text] = true
			todo.append(p)

func _process(_d: float) -> void:
	var now := Time.get_ticks_msec()
	if made: longest = maxi(longest, now - last)
	last = now
	if row.size() > 3: row.pop_front().queue_free()      # each stays for a few pictures, so the picture and shadow passes see it
	if made < todo.size():
		var m := ShaderMaterial.new()
		m.shader = load(todo[made])
		var one := MeshInstance3D.new()
		one.mesh = square
		one.material_override = m
		add_child(one)
		row.append(one)
		made += 1
		if made % 100 == 0: print("%d of %d after %.0f s" % [made, todo.size(), (now - from) / 1000.0])
	elif row.is_empty():
		print("done: %d shaders in %.0f s, longest %d ms" % [made, (now - from) / 1000.0, longest])
		get_tree().quit()
	elif row.size() <= 3:
		row.pop_front().queue_free()
