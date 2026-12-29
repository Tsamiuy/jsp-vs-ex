extends Node3D
## The rocks and craters a hard hit throws up. Folders FOLDER/mapNN_knock_* from stage_rocks.py: the model as
## stage_to_godot.py writes one, and moves.bin, 12 floats (x, y, z axis, place) for every piece and frame. The live
## block says which one plays, its frame and where it stands. The breaking parts of the stage (walls, roofs, trees) are
## the same kind of thing: FOLDER/mapNN_pieces.json names the folder for each entry of the stage's own table.
var view: Node3D
var folder := ""
var models := {}
var used := {}
var table: Array = []
var small: Array = []   # 2 Players on its smaller stage: the entry of our table for each entry of that stage's own
var own := false   # the table is the smaller stage's own (FOLDER/mapNNp_pieces.json), so nothing is translated
# the picture a rock is thinned out by, 4 x 4 dots, from 0 to 255: a dot goes when "gone" reaches its value
const DOTS: Array[int] = [231, 231, 24, 162, 231, 93, 162, 93, 24, 162, 231, 231, 162, 93, 231, 93]
var dots: ImageTexture

var to_make: PackedStringArray = []   # the sets of the stage that prepare() has not made yet
const ROOM := 24   # breaking parts in the block

func start(stage: Node3D, from: String) -> void:
	view = stage
	folder = from
	dots = ImageTexture.create_from_image(Image.create_from_data(4, 4, false, Image.FORMAT_L8, PackedByteArray(DOTS)))
	var stage_name := String(view.dir).get_file()
	var number := "map" + stage_name.substr(5, 2)
	table = read_table(number)
	var others := []   # the full stage's breaking parts, which the smaller stage does not need
	if stage_name.ends_with("p"):
		var of_small := read_table(number + "p")
		own = not of_small.is_empty()
		if own:
			others = table
			table = of_small
		else:
			print("live scene: no breaking parts of its own for %s, the full stage's are shown" % stage_name)
	for file in DirAccess.get_directories_at(folder):
		if (file.begins_with(number + "_") and not others.has(file)) or (own and table.has(file)):
			to_make.append(file)

func read_table(number: String) -> Array:
	var path := "%s/%s_pieces.json" % [folder, number]
	var list = JSON.parse_string(FileAccess.get_file_as_string(path)) if FileAccess.file_exists(path) else null
	return list if list is Array else []

## Reading a set takes 10 to 100 ms and a wall needs several, which would stop the picture at the hit. So all of the
## stage are made while it loads, one a call; true = done
func prepare() -> bool:
	if to_make.is_empty():
		return true
	var key: String = to_make[-1] + ":0"
	to_make.resize(to_make.size() - 1)
	if not used.has(key):
		used[key] = make(key.trim_suffix(":0"))
		if not used[key].is_empty():
			used[key].root.visible = false
	return to_make.is_empty()

## on = every set stands tiny in front of the camera, so that its shaders are ready too; for a few covered pictures
func try_out(camera: Camera3D, on: bool) -> void:
	for m: Dictionary in used.values():
		if not m.is_empty():
			m.root.visible = on
			m.root.global_transform = camera.global_transform * Transform3D(Basis().scaled(Vector3.ONE * 0.001),
					Vector3(0.0, 0.0, -1.0))

## at = where the rocks begin in the block, breaks = where the breaking parts do (-1 = a block without them)
func show_all(b: PackedByteArray, at: int, breaks := -1) -> void:
	var seen := {}
	var count := {}
	show_list(b, at, 4, false, seen, count)
	if breaks >= 0 and not table.is_empty():
		show_list(b, breaks, ROOM, true, seen, count)
	for key in used:
		if not seen.has(key) and not used[key].is_empty():
			used[key].root.visible = false

func show_list(b: PackedByteArray, at: int, most: int, breaking: bool, seen: Dictionary, count: Dictionary) -> void:
	for i in clampi(b.decode_s32(at), 0, most):
		var o := at + 16 + 80 * i
		var file := b.slice(o, o + 20).get_string_from_ascii()
		if breaking:
			var kind := b.decode_s32(o + 28)
			if not small.is_empty() and not own:
				kind = int(small[kind]) if kind >= 0 and kind < small.size() else -1
			if kind < 0 or kind >= table.size() or table[kind] == null:
				continue
			file = table[kind]
		else:
			file = file.replace("_2p", "")   # 2 Players has the same rocks under names of its own
			# Stage 06 calls its rocks knock_A to knock_D, the others by the name of the file.
			if not file.begins_with("map"):
				file = "map%s_%s00" % [String(view.dir).get_file().substr(5, 2), file]
		var n: int = count.get(file, 0)
		count[file] = n + 1
		var key := "%s:%d" % [file, n]
		if not used.has(key):
			used[key] = make(file)
		var m: Dictionary = used[key]
		if m.is_empty():
			continue
		seen[key] = true
		# in the last part of their life the game thins them out, dot by dot
		var gone := clampf(b.decode_float(o + 20), 0.0, 1.0)
		m.root.visible = visible_now() and gone < 1.0
		if gone != m.gone:
			m.gone = gone
			for piece: MeshInstance3D in m.pieces:
				if piece.get_meta("dots"):
					piece.set_instance_shader_parameter("gone", gone)
				else:
					piece.transparency = gone
		var f := b.slice(o + 32, o + 80).to_float32_array()
		m.root.transform = Transform3D(Vector3(f[0], -f[1], -f[2]), Vector3(-f[3], f[4], f[5]),
				Vector3(-f[6], f[7], f[8]), Vector3(-f[9], f[10], f[11]))
		var frame := clampi(int(b.decode_float(o + 24)), 0, m.model.frames - 1)
		if frame == m.frame:
			continue
		m.frame = frame
		var moves: PackedFloat32Array = m.model.moves
		for p in m.pieces.size():
			var q: int = 12 * (p * int(m.model.frames) + frame)
			m.pieces[p].transform = Transform3D(Vector3(moves[q], moves[q + 1], moves[q + 2]),
					Vector3(moves[q + 3], moves[q + 4], moves[q + 5]), Vector3(moves[q + 6], moves[q + 7],
					moves[q + 8]), Vector3(moves[q + 9], moves[q + 10], moves[q + 11]))

func visible_now() -> bool:
	return view.get("stage_on") != false

func make(file: String) -> Dictionary:
	if not models.has(file):
		models[file] = read(file)
	var model: Dictionary = models[file]
	if model.is_empty():
		return {}
	var root := Node3D.new()
	add_child(root)
	var pieces := []
	for mesh in model.meshes:
		var n := MeshInstance3D.new()
		n.mesh = mesh
		n.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		n.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
		var m := mesh.surface_get_material(0) as ShaderMaterial
		n.visible = m != null
		n.set_meta("dots", m != null and m.shader != null and "uniform float gone" in m.shader.code)
		root.add_child(n)
		pieces.append(n)
	return {"model": model, "root": root, "pieces": pieces, "frame": -1, "gone": 0.0}

func read(file: String) -> Dictionary:
	var dir := folder + "/" + file
	var text := FileAccess.get_file_as_string(dir + "/scene.json")
	if text == "":
		push_warning("no such rocks: " + dir)
		return {}
	var scene = JSON.parse_string(text)
	if not scene is Dictionary or not scene.get("meshes") is Array or scene.meshes.is_empty():
		push_warning("Invalid rock scene in " + dir)
		return {}
	var stride: int = 48 * scene.meshes.size()
	var bytes := FileAccess.get_file_as_bytes(dir + "/moves.bin")
	# Older sets only have the length of the file to go by.
	var frames := bytes.size() / stride
	if frames == 0 or bytes.size() % stride != 0 or scene.get("move_frames", frames) != frames:
		push_warning("Incomplete rock motion in " + dir + ". Run stage_rocks.py again.")
		return {}
	var moves := bytes.to_float32_array()
	var geo := FileAccess.get_file_as_bytes(dir + "/geometry.bin")
	var mats := {}
	var shapes: RefCounted = load("res://stage_shapes.gd").new()
	var meshes := []
	for rec: Dictionary in scene.meshes:
		var key := "%s|%s|%s|%s|%s" % [rec.material, rec.has("two_sided"), rec.get("blend"),
				int(rec.get("caster", 0)) == 2, rec.has("receiver")]
		if not mats.has(key):
			mats[key] = material(dir, scene, rec)
		meshes.append(shapes.shape(geo, rec, mats[key]))
	return {"meshes": meshes, "moves": moves, "frames": frames}

func material(dir: String, scene: Dictionary, rec: Dictionary) -> ShaderMaterial:
	var m: Dictionary = scene.materials.get(rec.material, {})
	var path = m.get("shader")
	if path == null or int(rec.get("caster", 0)) == 2:   # 2 = only throws a shadow in the game
		return null
	if rec.has("blend") and m.get("shader_blend") != null:
		path = (m.shader_blend as String).replace("%s", str(rec.blend))
	elif rec.has("receiver") and not rec.has("blend") and m.get("shader_us") != null:
		path = m.shader_us   # with the sun's shadow
	if rec.has("two_sided"):
		path = path.replace(".gdshader", "_two.gdshader")
	if scene.has("shader_files") and not scene.shader_files.has(path):
		return null
	var found: Array = scene.get("shader_files", {}).get(path, [path, {}])
	var s := ShaderMaterial.new()
	s.shader = view.shader_file(dir + "/" + found[0])
	view.set_values(s, m.get("values", {}))
	view.set_values(s, found[1])
	for u in m.textures:
		var t: Texture2D = (dots if m.textures[u] == "*TEXUNIT5" else null if str(m.textures[u]).begins_with("*")
				else view.tex(m.textures[u], dir))
		s.set_shader_parameter(u, t if t != null else view.gray)
	for k in ["exposure", "screen_mix"]:   # as the stage's own materials have it now
		if not view.game_mats.is_empty() and view.game_mats[0].get_shader_parameter(k) != null:
			s.set_shader_parameter(k, view.game_mats[0].get_shader_parameter(k))
	view.game_mats.append(s)
	return s
