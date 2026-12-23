extends "res://stage_view.gd"
## Plays a recorded match (match.json) on our stage with our fighters and the game's own camera and lens.
## STAGE=res://stage11  FRAMES="150,447,.." single pictures (numbers of the match's frames) or "400-700" a run of them; OUT=folder for the pictures
## The game's X axis points the other way than Godot's: x, the turn and the camera are mirrored here.
var match_data: Dictionary; var men := []
static var FX := OS.get_environment("JSTARS_FIGHTERS_DIR").path_join("") if OS.get_environment("JSTARS_FIGHTERS_DIR") != "" else ProjectSettings.globalize_path("res://").path_join("../")   # the folder with models, fighters and effects: the one this project is in, unless the setting names another

func play_match(cam: Camera3D) -> void:
	match_data = JSON.parse_string(FileAccess.get_file_as_string("res://match.json")); cam.keep_aspect = Camera3D.KEEP_WIDTH
	var used := {}
	for f in match_data.frames:
		for i in f.u.size(): if f.u[i].size() > 1: used[i] = true
	for i in match_data.units.size(): men.append(add_man(match_data.units[i].model) if used.has(i) else {})
	var todo := []
	for w in OS.get_environment("FRAMES").split(","):
		var r := w.split("-")
		for k in range(int(r[0]), int(r[r.size() - 1]) + 1): todo.append(k)
	var out := OS.get_environment("OUT") if OS.get_environment("OUT") != "" else "out"; DirAccess.make_dir_recursive_absolute(out)
	show_frame(todo[0], cam); await expose(game_mats); var t0 := Time.get_ticks_msec(); var cost := 0
	for n in todo.size():
		var c0 := Time.get_ticks_usec(); show_frame(todo[n], cam); cost += Time.get_ticks_usec() - c0
		for i in (6 if todo.size() < 40 else 1): await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var img := get_viewport().get_texture().get_image()
		if todo.size() < 40: img.save_png(out + "/%05d.png" % todo[n])
		else: img.resize(640, 360, Image.INTERPOLATE_BILINEAR); img.save_jpg(out + "/%05d.jpg" % todo[n], 0.9)
	print("frames shown ", todo.size(), " seconds ", (Time.get_ticks_msec() - t0) / 1000.0, " posing ms a frame ", cost / 1000.0 / todo.size())
	for m in men: if m.has("missing") and not m.missing.is_empty(): print("motions not in the model file: ", m.missing.keys())
	get_tree().quit()

func show_frame(k: int, cam: Camera3D) -> void:
	var f: Dictionary = match_data.frames[clampi(k, 0, match_data.frames.size() - 1)]; var v: Array = f.view
	var right := Vector3(-v[0][0], v[1][0], v[2][0]); var up := Vector3(-v[0][1], v[1][1], v[2][1]); var ahead := Vector3(-v[0][2], v[1][2], v[2][2])
	cam.global_transform = Transform3D(Basis(right, up, -ahead), -(right * v[3][0] + up * v[3][1] + ahead * v[3][2])); cam.fov = f.fov
	for i in men.size():
		if men[i].is_empty(): continue
		var u: Array = f.u[i]; var m: Dictionary = men[i]; m.spot.visible = u.size() > 1
		if u.size() < 2: continue
		m.spot.position = Vector3(-u[1], u[2], u[3]); m.spot.rotation = Vector3(0, -u[5], 0)
		var a: String = u[7]
		if not m.ap.has_animation(a): m.missing[a] = true; continue
		if m.ap.current_animation != a: m.ap.play(a, 0.0)
		m.ap.seek(minf(u[8] / 30.0, m.ap.get_animation(a).length), true)      # the files are stamped 30, the game's motion time is in frames
		m.sk.set_bone_pose_position(0, m.sk.get_bone_rest(0).origin)           # the way forward is already in the place
		for x in m.meshes: x[0].visible = visible_part(m.parts, x[1], a, u[8])

## as add_fighter() in stage_view.gd, but every part is dressed, since a motion can show and hide them
func add_man(model: String) -> Dictionary:
	var from := FX + "fighters/" + model; var doc := GLTFDocument.new(); var st := GLTFState.new()
	if doc.append_from_file(FX + "models/" + model + ".glb", st) != OK: print("no model ", model); return {}
	var man: Node3D = doc.generate_scene(st); var spot := Node3D.new(); add_child(spot); spot.add_child(man)
	var info: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(from + "/fighter.json"))["materials"]; var meshes := []
	for n in man.find_children("*", "MeshInstance3D", true, false):
		meshes.append([n, str(n.get_meta("extras", {}).get("jstars_path", ""))]); var made := ArrayMesh.new()
		for k in n.mesh.get_surface_count():
			var old: Material = n.mesh.surface_get_material(k); var mname: String = old.resource_name if old else ""
			var tool := SurfaceTool.new(); tool.create_from(n.mesh, k); tool.generate_tangents(); made = tool.commit(made)
			if not info.has(mname): made.surface_set_material(k, old); print("no shader for ", mname); continue
			var sm := ShaderMaterial.new(); sm.shader = shader_file(from + "/" + info[mname]["shader"]); set_values(sm, info[mname].get("values", {}))
			for u in info[mname]["textures"]:
				var f: String = info[mname]["textures"][u]; var tt: Texture2D = gray if f.begins_with("*") else tex(f, from)
				sm.set_shader_parameter(u, tt if tt != null else gray)
			set_light(sm); if not game_mats.is_empty(): sm.set_shader_parameter("exposure", game_mats[0].get_shader_parameter("exposure"))   # a fighter that comes in later
			sm.set_shader_parameter("screen_mix", true); game_mats.append(sm); made.surface_set_material(k, sm)
		n.mesh = made; n.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_DOUBLE_SIDED; n.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
	preload("res://fighter_light.gd").follow(man)
	var ap: AnimationPlayer = man.find_child("AnimationPlayer", true, false); ap.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	return {spot = spot, ap = ap, sk = man.find_children("*", "Skeleton3D", true, false)[0], meshes = meshes, parts = JSON.parse_string(FileAccess.get_file_as_string(from + "/parts.json")), missing = {}}

## parts.json says what is hidden and what the motion shows; form = the fighter's form now (0 the usual one)
var form := 0
func visible_part(parts: Dictionary, path: String, motion: String, frame: float) -> bool:
	for node in parts.shadow_only: if path.begins_with(node): return false
	for node in parts.forms: if path.begins_with(node) and int(parts.forms[node]) & (1 << form) == 0: return false
	var keys: Dictionary = parts.motions.get(motion, {})
	for node in keys:
		if path.begins_with(node + "|"):
			var on := true
			for k in keys[node]: if k[0] <= frame: on = k[1] > 0.5
			if not on: return false
	for node in parts.hidden: if path.begins_with(node + "|") and not keys.has(node): return false
	return true
