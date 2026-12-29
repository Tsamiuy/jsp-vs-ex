extends "res://stage_view.gd"
## The base of live_play.gd: add_man() loads a fighter, visible_part() says which parts show. By itself it is a test:
## it plays a recorded match (match.json, not made by this kit) on our stage with the game's own camera and lens.
## STAGE=res://stage11 FRAMES="150,447,.." single pictures (numbers of the match's frames) or "400-700" a run of them;
## OUT=folder for the pictures
## The game's X axis points the other way than Godot's: x, the turn and the camera are mirrored here.
var match_data: Dictionary
var men := []
# the folder with models, fighters and effects: the one this project is in, unless the setting names another
static var FX := OS.get_environment("JSTARS_FIGHTERS_DIR").path_join("") \
		if OS.get_environment("JSTARS_FIGHTERS_DIR") != "" \
		else ProjectSettings.globalize_path("res://").path_join("../")

func play_match(cam: Camera3D) -> void:
	match_data = JSON.parse_string(FileAccess.get_file_as_string("res://match.json"))
	cam.keep_aspect = Camera3D.KEEP_WIDTH
	var used := {}
	for f in match_data.frames:
		for i in f.u.size():
			if f.u[i].size() > 1:
				used[i] = true
	for i in match_data.units.size():
		men.append(add_man(match_data.units[i].model) if used.has(i) else {})
	var todo := []
	for w in OS.get_environment("FRAMES").split(","):
		var r := w.split("-")
		for k in range(int(r[0]), int(r[r.size() - 1]) + 1):
			todo.append(k)
	var out := OS.get_environment("OUT") if OS.get_environment("OUT") != "" else "out"
	DirAccess.make_dir_recursive_absolute(out)
	show_frame(todo[0], cam)
	await expose(game_mats)
	var t0 := Time.get_ticks_msec()
	var cost := 0
	for n in todo.size():
		var c0 := Time.get_ticks_usec()
		show_frame(todo[n], cam)
		cost += Time.get_ticks_usec() - c0
		for i in (6 if todo.size() < 40 else 1):
			await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var img := get_viewport().get_texture().get_image()
		if todo.size() < 40:
			img.save_png(out + "/%05d.png" % todo[n])
		else:
			img.resize(640, 360, Image.INTERPOLATE_BILINEAR)
			img.save_jpg(out + "/%05d.jpg" % todo[n], 0.9)
	print("frames shown ", todo.size(), " seconds ", (Time.get_ticks_msec() - t0) / 1000.0, " posing ms a frame ",
			cost / 1000.0 / todo.size())
	for m in men:
		if m.has("missing") and not m.missing.is_empty():
			print("motions not in the model file: ", m.missing.keys())
	get_tree().quit()

func show_frame(k: int, cam: Camera3D) -> void:
	var f: Dictionary = match_data.frames[clampi(k, 0, match_data.frames.size() - 1)]
	var v: Array = f.view
	var right := Vector3(-v[0][0], v[1][0], v[2][0])
	var up := Vector3(-v[0][1], v[1][1], v[2][1])
	var ahead := Vector3(-v[0][2], v[1][2], v[2][2])
	cam.global_transform = Transform3D(Basis(right, up, -ahead), -(right * v[3][0] + up * v[3][1] + ahead * v[3][2]))
	cam.fov = f.fov
	for i in men.size():
		if men[i].is_empty():
			continue
		var u: Array = f.u[i]
		var m: Dictionary = men[i]
		m.spot.visible = u.size() > 1
		if u.size() < 2:
			continue
		m.spot.position = Vector3(-u[1], u[2], u[3])
		m.spot.rotation = Vector3(0, -u[5], 0)
		var a: String = u[7]
		if not m.ap.has_animation(a):
			m.missing[a] = true
			continue
		if m.ap.current_animation != a:
			m.ap.play(a, 0.0)
		# the files are stamped 30, the game's motion time is in frames
		m.ap.seek(minf(u[8] / 30.0, m.ap.get_animation(a).length), true)
		m.sk.set_bone_pose_position(0, m.sk.get_bone_rest(0).origin)   # the way forward is already in the place
		for x in m.meshes:
			x[0].visible = visible_part(m.parts, x[1], a, u[8])

# Making a fighter from a model file takes one to three seconds, mostly for its hundreds of motions. So a file is read
# once, on a thread of its own when it is known early (read_ahead), and everybody with that model gets a copy; the last
# 16 are kept, until a match without them is prepared (keep_only).
static var reading := {}   # model -> the thread that makes its scene
static var kept_models := {}   # model -> the scene of the file, never in the tree; the one used last is at the end

## asked again and again until is_read(): a quarter of the processor's threads work at the same time, 6 at most
static func read_ahead(model: String) -> void:
	if kept_models.has(model) or reading.has(model):
		return
	if reading.values().filter(func(t): return t.is_alive()).size() >= clampi(OS.get_processor_count() / 4, 1, 6):
		return
	reading[model] = Thread.new()
	reading[model].start(_read.bind(model), Thread.PRIORITY_LOW)

static func _read(model: String) -> Node3D:
	var doc := GLTFDocument.new()
	var st := GLTFState.new()
	# its pictures are not needed: add_man() takes the game's own ones from the fighter's folder
	st.handle_binary_image = GLTFState.HANDLE_BINARY_DISCARD_TEXTURES
	if doc.append_from_file(FX + "models/" + model + ".glb", st) != OK:
		return null
	return doc.generate_scene(st)

## true = add_man() does not have to wait for the file
static func is_read(model: String) -> bool:
	return kept_models.has(model) or reading.has(model) and not reading[model].is_alive()

static func _finish(model: String) -> Node3D:
	# the thread makes textures, and those may wait for this thread's turn at the drawing
	while reading[model].is_alive():
		RenderingServer.force_sync()
		OS.delay_msec(1)
	var made: Node3D = reading[model].wait_to_finish()
	reading.erase(model)
	return made

static func _copy(model: String) -> Node3D:
	var first: Node3D = kept_models.get(model)
	if first == null:
		first = _finish(model) if reading.has(model) else _read(model)
		if first == null:
			return null
	kept_models.erase(model)
	kept_models[model] = first
	if kept_models.size() > 16:
		var old: String = kept_models.keys()[0]
		kept_models[old].free()
		kept_models.erase(old)
	return first.duplicate()

## a new match: the models of the one before go, unless they are in this one too. So do files that were read ahead for
## somebody who never came; one that is still being read goes at the next match
static func keep_only(models: Array) -> void:
	for m in reading.keys():
		if not models.has(m) and not reading[m].is_alive():
			var made := _finish(m)
			if made:
				made.free()
	for m in kept_models.keys():
		if not models.has(m):
			kept_models[m].free()
			kept_models.erase(m)

## the game ends
static func drop_models() -> void:
	for m in reading.keys():
		var made := _finish(m)
		if made:
			made.free()
	for m in kept_models:
		kept_models[m].free()
	kept_models.clear()

## as add_fighter() in stage_view.gd, but every part is dressed, since a motion can show and hide them
func add_man(model: String) -> Dictionary:
	var from := FX + "fighters/" + model
	var man := _copy(model)
	if man == null:
		print("no model ", model)
		return {}
	var spot := Node3D.new()
	add_child(spot)
	spot.add_child(man)
	var info: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(from + "/fighter.json"))["materials"]
	var meshes := []
	for n in man.find_children("*", "MeshInstance3D", true, false):
		meshes.append([n, str(n.get_meta("extras", {}).get("jstars_path", ""))])
		var made := ArrayMesh.new()
		var names := []
		for k in n.mesh.get_surface_count():
			var old: Material = n.mesh.surface_get_material(k)
			var mname: String = old.resource_name if old else ""
			names.append(mname)
			var tool := SurfaceTool.new()
			tool.create_from(n.mesh, k)
			tool.generate_tangents()
			made = tool.commit(made)
			if not info.has(mname):
				made.surface_set_material(k, old)
				print("no shader for ", mname)
				continue
			var sm := ShaderMaterial.new()
			sm.shader = shader_file(from + "/" + info[mname]["shader"])
			set_values(sm, info[mname].get("values", {}))
			for u in info[mname]["textures"]:
				var f: String = info[mname]["textures"][u]
				var tt: Texture2D = gray if f.begins_with("*") else tex(f, from)
				sm.set_shader_parameter(u, tt if tt != null else gray)
			sm.set_meta("textures", info[mname]["textures"])   # for another set of colours (colours.gd)
			set_light(sm)
			# the group the game's colour files name it by (colours.gd)
			if info[mname].has("event"):
				sm.set_meta("event", int(info[mname]["event"]))
			if info[mname].has("form_mix"):
				sm.set_meta("form_mix", info[mname]["form_mix"])
			# a fighter that comes in later
			if not game_mats.is_empty():
				sm.set_shader_parameter("exposure", game_mats[0].get_shader_parameter("exposure"))
			sm.set_shader_parameter("screen_mix", true)
			game_mats.append(sm)
			made.surface_set_material(k, sm)
		n.mesh = made
		n.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_DOUBLE_SIDED
		for k in names.size():
			if info.has(names[k]):
				see_through(n, made.surface_get_material(k), info[names[k]], meshes[-1][1], from)
				if not info[names[k]].get("on_screen", true) \
						and info[names[k]].get("see_through", {}).has(meshes[-1][1]):
					light_mats.append(made.surface_get_material(k))
		n.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
	var light := preload("res://fighter_light.gd").follow(man)
	var ap: AnimationPlayer = man.find_child("AnimationPlayer", true, false)
	# the models of Ultimate Attack scenes have no motions of their own
	if ap == null:
		ap = AnimationPlayer.new()
		man.add_child(ap)
	ap.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	return {spot = spot, ap = ap, sk = man.find_children("*", "Skeleton3D", true, false)[0], meshes = meshes,
			parts = JSON.parse_string(FileAccess.get_file_as_string(from + "/parts.json")), missing = {},
			from = from, light = light}

## see-through parts that are mixed with the light behind them (in_light_picture in fighter_to_godot.py)
var light_mats: Array[ShaderMaterial] = []

## parts.json says what is hidden and what the motion shows; form = the fighter's form now (0 the usual one)
var form := 0

func visible_part(parts: Dictionary, path: String, motion: String, frame: float) -> bool:
	for node in parts.shadow_only:
		if path.begins_with(node):
			return false
	for node in parts.forms:
		if path.begins_with(node) and int(parts.forms[node]) & (1 << form) == 0:
			return false
	var keys: Dictionary = parts.motions.get(motion, {})
	for node in keys:
		if below(path, node):
			var on := true
			for k in keys[node]:
				if k[0] <= frame:
					on = k[1] > 0.5
			if not on:
				return false
	for node in parts.hidden:
		if below(path, node) and not keys.has(node):
			return false
	return true

## a mesh is called like its node with ":material" behind it: "|" finds the nodes above it, ":" its own
func below(path: String, node: String) -> bool:
	return path.begins_with(node + "|") or path.begins_with(node + ":")
