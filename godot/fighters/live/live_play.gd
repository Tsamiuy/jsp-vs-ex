extends "res://play.gd"
## The running game's fight on our stage with our fighters: takes one block of live_link.h per picture. The game sends
## all of ll_full (live_link_copy_all, ALL bytes); shorter saved blocks work too: 1024 bytes = places and motions only,
## BIG = also the game's finished bones (its own change between motions, moving cloth and faces), FULL = also the
## effects, MOST = also the stage's breakable pieces, ALL = also the backdrop and the names of scene motions,
## MORE = also which parts of a model the game shows (without them the rules of parts.json count), the models that
## only scenes have, and the rocks of hard hits; the whole block = also what recolours the fighters now (colours.gd).
## NO_BONES=1 poses the fighters from the motions in the .glb files instead. Set `source` to a Callable that gives the
## newest block as a PackedByteArray (empty = nothing yet); show_block() poses the scene.
## Test without the game: BLOCKS=file with saved blocks, one behind the other, all of one size; OUT=folder for the
## pictures (has to be set); FRAMES="12,40-90": block 12, then block 90 after all blocks from 40 on were played.
## PREPARE=1 loads the effects first, as before a match; STEPWISE=1 draws every block of such a run and prints the slow
## ones (over 25 ms).
var source := Callable()
var crew := {}
var last_frame := -1
var camera: Camera3D
const BIG := 99328
const FULL := 105488
const MOST := 107616
const ALL := 109696
# a block that also has the parts the game shows, the models of scenes and the rocks. PROPS, ROCKS = where the models
# and the rocks begin; the list of shown parts lies right before the models
const MORE := 147408
const LIGHT := 149680   # the light each unit carries, 8 floats
const SCREENS := 149936   # stage 11: the picture behind each of its 24 doors, a byte each
const PROPS := 109856
const ROCKS := 147072
const VIEWS := 155808   # how many pictures are on the screen, and at + 28 the near cut of the first one
const CLOCKS := 155760   # how far the parts of the stage that move by themselves are, in the newest blocks
const BREAKS := 151504   # the breaking parts of the stage, in the newest blocks
var fx: Node3D
var zoom: CanvasLayer
var use_bones := OS.get_environment("NO_BONES") == ""

## Materials whose shader text is the same apart from the comments share one shader, so the graphics card builds it
## once. how = back: the stage's shaders are also turned to one side (CULL=off leaves both); "" = only sharing
## (fighters)
var shared_shaders := {}
var comment := RegEx.create_from_string("//[^\n]*")

func share(n: Node, how: String, done: Dictionary) -> void:
	if n is MeshInstance3D and n.mesh:
		for k in n.mesh.get_surface_count():
			var m: Material = n.get_active_material(k)
			while m is ShaderMaterial and not done.has(m):
				done[m] = true
				if m.shader:
					var code: String = comment.sub(m.shader.code, "", true)
					if how != "":
						code = code.replace("cull_disabled", "cull_" + how)
					if not shared_shaders.has(code):
						var sh := Shader.new()
						sh.code = code
						shared_shaders[code] = sh
					if m.shader != shared_shaders[code]:
						m.shader = shared_shaders[code]
				m = m.next_pass
	for c in n.get_children():
		share(c, how, done)

## The stage's breakable pieces as the game has them now: number, hidden bits, name numbers (behind the effects in the
## block)
var piece_bits := PackedByteArray()
var piece_names := PackedByteArray()   # the name numbers these bits belong to; others = the stage of another match

func _init() -> void:
	pieces = {}

func show_pieces(b: PackedByteArray) -> void:
	var n := clampi(b.decode_s32(FULL), 0, 512)
	var bits := b.slice(FULL + 16, FULL + 80)
	var names := b.slice(FULL + 80, FULL + 80 + 4 * n)
	if n == 0 or bits == piece_bits and names == piece_names:
		return
	if names != piece_names:
		piece_names = names
		piece_bits.clear()
		fit_small_stage(b, n)
	var broken := {}
	for i in n:
		var gone := bits[i >> 3] >> (i & 7) & 1
		if gone:
			broken[b.decode_u32(FULL + 80 + 4 * i)] = true
		if piece_bits.is_empty() or gone != (piece_bits[i >> 3] >> (i & 7) & 1):
			for m in pieces.get(b.decode_u32(FULL + 80 + 4 * i), []):
				m.visible = gone == 0
	for f: Array in follow:
		var whole: bool = not f[1].any(func(k): return broken.has(int(k)))
		for m in pieces.get(int(f[0]), []):
			m.visible = whole
	piece_bits = bits

## 2 Players is played on a smaller stage with pieces and a table of its own. Where that one is not converted
## (stageNNp), the full stage is shown.
## mapNN_two.json (stage_rocks.py) says how they fit. follow = pieces only the full stage has: number and the numbers
## of the pieces it goes with
var follow: Array = []
var own_pieces := {}   # `pieces` as the stage was built, before a smaller stage's numbers came to them
var built_visible := {}   # each of their meshes -> whether it showed then

func small_stage() -> Dictionary:
	var file := rocks_folder().path_join("map%s_two.json" % dir.get_file().substr(5, 2))
	var two = JSON.parse_string(FileAccess.get_file_as_string(file)) if FileAccess.file_exists(file) else null
	return two if two is Dictionary else {}

func fit_small_stage(b: PackedByteArray, n: int) -> void:
	if dir.ends_with("p"):   # the smaller stage itself: _make_rocks() has done all there is
		return
	# the full stage as it was built: the match before may have been one of the other kind, or left ruins the smaller
	# stage has no number for
	if own_pieces.is_empty():
		own_pieces = pieces
		for of_one: Array in pieces.values():
			for m in of_one:
				built_visible[m] = m.visible
	for m in built_visible:
		m.visible = built_visible[m]
	follow = []
	pieces = own_pieces.duplicate(true)
	_make_rocks()
	rocks.small = []
	var two := small_stage()
	if two.is_empty():
		return
	var there := {}
	for i in n:
		there[b.decode_u32(FULL + 80 + 4 * i)] = true
	if two.full.any(func(k): return there.has(int(k))):
		return
	for k in two.names:
		for x in two.names[k]:
			pieces.get_or_add(int(k), []).append_array(pieces.get(int(x), []))
	follow = two.follow
	rocks.small = two.parts
	print("live scene: the smaller stage of 2 Players, %d pieces follow" % follow.size())

## In the Victory Burst and in the scenes of Ultimate Attacks the game does not draw the stage: only the fighters and
## the effects on one colour. The block says when, and which colour
var stage_nodes := []
var stage_on := true
var backdrop: MeshInstance3D

func show_stage(on: bool, b := PackedByteArray()) -> void:
	if not on:
		_make_backdrop()
		backdrop.show_back(b, b.decode_u32(MOST + 4), b.decode_float(MOST + 8), MOST + 16)
	for m in light_mats:
		m.set_shader_parameter("behind", 1.0 if on else (b.decode_u32(MOST + 4) & 255) / 255.0)
	if b.size() >= ALL:
		set_brightness(b.decode_float(MOST + 8), b.decode_float(MOST + 12))
	if on == stage_on:
		return
	stage_on = on
	for n in stage_nodes:
		n.visible = on
	show_rays(on)
	scene_light(not on)
	if backdrop != null:
		backdrop.visible = not on

## the brightness of the whole picture and where the glow starts: a stage has its own two numbers, the scenes without a
## stage two others
var bright := Vector2.ZERO
var bright_for := 0

func set_brightness(exposure: float, glow_from: float) -> void:
	if exposure <= 0.0 or bright == Vector2(exposure, glow_from) and bright_for == game_mats.size():
		return
	bright = Vector2(exposure, glow_from)
	bright_for = game_mats.size()
	for m in game_mats:
		m.set_shader_parameter("exposure", exposure)
	if bloom_mat != null:
		bloom_mat.set_shader_parameter("threshold", glow_from)

func play_match(cam: Camera3D) -> void:
	stage_nodes = get_children().filter(func(n): return n is Node3D and n.visible and not n is Camera3D and not n is Light3D)
	var how := OS.get_environment("CULL")
	# the game draws nearly every stage part from one side: a ceiling below the camera is not in the way
	var done := {}
	# stages converted with shared shader files have one-sided shaders of their own, each text once
	var new_files := FileAccess.get_file_as_string(dir + "/scene.json").contains("\"shader_files\"")
	if not new_files:
		share(self, "back" if how == "" else "" if how == "off" else how, done)
	print("stage: ", done.size(), " materials, ", shared_shaders.size(), " shaders")
	camera = cam
	cam.keep_aspect = Camera3D.KEEP_WIDTH
	if OS.get_environment("LINEUP") != "":
		await lineup(OS.get_environment("LINEUP").split(","))
		return
	# live: the brightness is a fixed number per stage (the PC port never hands the measured average back), so it is
	# right from the first picture
	if OS.get_environment("BLOCKS") == "":
		if OS.get_environment("AUTO_EXPOSURE") != "1":
			for m in game_mats:
				m.set_shader_parameter("exposure", auto_key / maxf(auto_offset, 0.0001))
				m.set_shader_parameter("screen_mix", true)
			if bloom_mat != null:
				bloom_mat.set_shader_parameter("threshold", bloom_offset)
		return
	var all := FileAccess.get_file_as_bytes(OS.get_environment("BLOCKS"))
	var size := maxi(all.decode_u32(4), 1024)   # every block says its own size
	var out := OS.get_environment("OUT")
	DirAccess.make_dir_recursive_absolute(out)
	if OS.get_environment("PREPARE") == "1":   # as the running game does it before a match
		show_block(all.slice(0, size))
		var t0 := Time.get_ticks_msec()
		var who := range(all.decode_s32(24)).map(func(i): return "%03d" % all.decode_s32(112 + 96 * i + 8))
		while not load_effects(who):
			await get_tree().process_frame
		var t1 := Time.get_ticks_msec()
		while not try_effects():
			await get_tree().process_frame
		print("effects made ahead: read ", t1 - t0, " ms, tried ", Time.get_ticks_msec() - t1, " ms")
	for w in OS.get_environment("FRAMES").split(","):
		if "-" in w:   # "a-b": all blocks from a on first, so the effects are as old as in the game
			for i in range(int(w.get_slice("-", 0)), int(w.get_slice("-", 1))):
				var t := Time.get_ticks_usec()
				show_block(all.slice(i * size, i * size + size))
				if OS.get_environment("STEPWISE") == "1":   # one block a picture, and how long each took
					await RenderingServer.frame_post_draw
					var ms := (Time.get_ticks_usec() - t) / 1000.0
					if ms > 25.0:
						print("block ", i, " took %.1f ms" % ms)
			w = w.get_slice("-", 1)
		var b := all.slice(int(w) * size, int(w) * size + size)
		show_block(b)
		await expose(game_mats)
		bright = Vector2.ZERO
		var c0 := Time.get_ticks_usec()
		show_block(b)
		print("posing us ", Time.get_ticks_usec() - c0)
		for i in 6:
			await get_tree().process_frame
		await RenderingServer.frame_post_draw
		get_viewport().get_texture().get_image().save_png(out + "/%05d.png" % int(w))
		if fx != null and OS.get_environment("FX_LIST") != "":
			print("== picture ", w)
			fx.list(camera)
	for k in crew:
		if not crew[k].is_empty() and not crew[k].missing.is_empty():
			print("motions not in the model file: ", k, crew[k].missing.keys())
	print("video memory MB ", snappedf(Performance.get_monitor(Performance.RENDER_VIDEO_MEM_USED) / 1048576.0, 0.1),
			" textures ", snappedf(Performance.get_monitor(Performance.RENDER_TEXTURE_MEM_USED) / 1048576.0,
			0.1), " buffers ", snappedf(Performance.get_monitor(Performance.RENDER_BUFFER_MEM_USED) / 1048576.0, 0.1))
	get_tree().quit()

func _process(_dt: float) -> void:
	if camera != null and source.is_valid():
		var b: PackedByteArray = source.call()
		if b.size() >= 1024 and b.decode_u32(12) != last_frame:
			show_block(b)
	super(_dt)   # also for saved moments: the camera of the glow follows there

## true = a running fight was shown
func show_block(b: PackedByteArray) -> bool:
	if b.size() < 1024 or b.decode_u32(0) != 0x314B4C4A:
		return false
	last_frame = b.decode_u32(12)
	if b.decode_s32(16) == 0:
		for k in crew:
			if not crew[k].is_empty():
				crew[k].spot.visible = false
		# else the last smear stays over the results and the menus
		if zoom != null:
			zoom.set_blur(0.0, 0.0, 1.0)
			zoom.set_fade(Color.TRANSPARENT)
		if fx != null:
			fx.show_effects(b, 0, 0, camera)
		show_stage(true)
		return false
	var v := []
	for i in 16:
		v.append(b.decode_float(48 + 4 * i))
	var right := Vector3(-v[0], v[4], v[8])
	var up := Vector3(-v[1], v[5], v[9])
	var ahead := Vector3(-v[2], v[6], v[10])
	camera.global_transform = Transform3D(Basis(right, up, -ahead), -(right * v[12] + up * v[13] + ahead * v[14]))
	camera.fov = b.decode_float(28)
	if b.size() < VIEWS + 32 or b.decode_s32(VIEWS) > 0:   # 0: no view could be read in this step, the last one stays
		var cut := b.decode_float(VIEWS + 28) if b.size() >= VIEWS + 32 else 0.0
		camera.near = cut if cut > 0.0 else 0.1
	if zoom == null:
		_make_zoom()
	# at the end of a match the game puts its settings back: strength 1 over a way of 0 = no blur
	zoom.set_blur(b.decode_float(884) if b.decode_float(892) > 0.0 else 0.0, b.decode_float(888), b.decode_float(892))
	zoom.set_fade(Color.hex(b.decode_u32(1012)))
	var seen := {}
	var keys := []
	for i in b.decode_s32(24):
		var o := 112 + 96 * i
		var unit := b.decode_s32(o)
		var chr := b.decode_s32(o + 8)
		var key := "%d:%03d" % [unit, chr]
		keys.append(key)
		var shown := b.decode_u32(o + 36) != 0
		var own := "%03d" % chr
		# the second form has a model of its own
		if b.decode_u32(o + 92) == 1 and b.decode_u32(o + 72) == second_bones(own):
			own += "_1"
			key += "_1"
			keys[i] = key
		# 100 = the model of the Ultimate Attack scene
		if b.decode_u32(o + 92) == 100:
			own += "_ult"
			key += "_ult"
			keys[i] = key
		if not crew.has(key):
			# somebody who joins a running match: the file is read on a thread, and he is drawn as soon as it is there.
			# The game lists him some time before he is seen
			if not read_man(own):
				continue
			var t := Time.get_ticks_msec()
			crew[key] = make_man(own)
			print("joined the match: ", key, ", ", Time.get_ticks_msec() - t, " ms")
		var m: Dictionary = crew[key]
		if not shown:   # an invisible fighter still moves: what hangs on his body goes with him
			if not m.is_empty() and use_bones and b.size() >= BIG and b.decode_u32(o + 72) == m.map.size():
				m.spot.position = Vector3(-b.decode_float(o + 40), b.decode_float(o + 44), b.decode_float(o + 48))
				m.spot.rotation = Vector3(0, -b.decode_float(o + 56), 0)
				set_bones(m, b, 1024 + i * 12288, m.map.size())
			continue
		seen[key] = true
		if m.is_empty():
			continue
		form = clampi(b.decode_u32(o + 88), 0, 7)
		preload("res://colours.gd").change(m, form)
		preload("res://colours.gd").dress(m, b.decode_u32(o + 84) >> 16 & 255, tex)
		var look := b.decode_u32(o + 84)
		haunt(m, look & 8 != 0, look & 0x10 != 0 if fx != null and fx.split else look & 8 != 0)
		m.spot.visible = true
		m.spot.position = Vector3(-b.decode_float(o + 40), b.decode_float(o + 44), b.decode_float(o + 48))
		m.spot.rotation = Vector3(0, -b.decode_float(o + 56), 0)
		var num := b.decode_s32(o + 12)
		var n := b.decode_u32(o + 72) if use_bones and b.size() >= BIG else 0
		if n != m.map.size():
			n = 0
		var a := motion_name(m, num, b.decode_s32(o + 16), b.decode_float(o + 28), unit >= 4) if num >= 0 else ""
		# an Ultimate gives no motion number: the bones are right all the same, the parts are the usual ones
		if a == "" or not m.ap.has_animation(a):
			if n > 0:
				set_bones(m, b, 1024 + i * 12288, n)
			if num >= 0:
				m.missing[[num, a]] = true
			else:
				a = scene_motion(b, i)
			if not show_parts(m, b, i):
				for x in m.meshes:
					x[0].visible = visible_part(m.parts, x[1], a, b.decode_float(o + 20))
			continue
		var time := b.decode_float(o + 20)
		if m.ap.current_animation != a:
			m.ap.play(a, 0.0)
		if n > 0:
			m.ap.seek(minf(time / 30.0, m.ap.get_animation(a).length), true)
			set_bones(m, b, 1024 + i * 12288, n)
		else:
			m.ap.seek(minf(time / 30.0, m.ap.get_animation(a).length), true)
			m.sk.set_bone_pose_position(0, m.sk.get_bone_rest(0).origin)
		if not show_parts(m, b, i):
			for x in m.meshes:
				x[0].visible = visible_part(m.parts, x[1], a, time)
	if b.size() >= MOST:
		show_pieces(b)   # before the rocks: it says whose numbers the breaking parts have
	if b.size() >= MORE:
		show_props(b, seen)
		show_rocks(b)
	for k in crew:
		if not seen.has(k) and not crew[k].is_empty():
			crew[k].spot.visible = false
		for t in crew[k].get("twins", []):   # after the parts of this step are chosen
			t[0].visible = crew[k].haunted in [1, 2] and t[1].visible
	if b.size() >= SCREENS + 24:
		set_pictures(b.slice(SCREENS, SCREENS + 24))
	if b.size() >= MOST:
		show_second_sky(b.decode_float(FULL + 4))
	if b.size() >= CLOCKS + 48 and motion != null:
		motion.set_clocks(b, CLOCKS)
	if b.size() >= FULL and OS.get_environment("NO_FX") == "":
		_make_fx()
		fx.warm("shared")
		for i in b.decode_s32(24):
			fx.warm("%03d" % b.decode_s32(112 + 96 * i + 8))
		listed.clear()
		for i in b.decode_s32(24):
			listed.append(crew.get(keys[i] if i < keys.size() else "", {}))
		for i in mini(listed.size(), 6):
			if not listed[i].is_empty():
				preload("res://colours.gd").show(listed[i], b, i)
		if b.size() >= LIGHT + 256:
			for i in listed.size():
				var o := LIGHT + 32 * i
				if listed[i].get("light") != null and b.decode_float(o + 12) > 0.0:
					listed[i].light.set_own(Vector3(b.decode_float(o), b.decode_float(o + 4), b.decode_float(o + 8)),
							b.decode_float(o + 16), b.decode_float(o + 20))
		show_stage(b.size() < ALL or b.decode_u32(MOST) == 0, b)
		fx.show_effects(b, BIG + 16, clampi(b.decode_s32(BIG), 0, 64), camera)
	return true

## Everything of the effects that is else made when it is first needed, which stops the picture for a moment. Two steps,
## each called once a picture until it says true: load_effects: the effect files of these characters (their three-digit
## numbers) and the shared ones, their pictures, the effects' own programs. The 3D picture may be off. try_effects: with
## the 3D picture on and the fighters made: draws the effects' pictures, the zoom blur, the backdrop of the scenes and
## the grey close-up shape once each. Both do the same for the stage's rocks and broken pieces. Cover the picture
## meanwhile.
func load_effects(numbers: Array) -> bool:
	_make_fx()
	if zoom == null:
		_make_zoom()
	_make_backdrop()
	_make_rocks()
	var ready: bool = rocks.prepare()
	return fx.load_ahead(["shared"] + numbers, camera) and ready

var trying := 0

func try_effects() -> bool:
	trying += 1
	var men := crew.values().filter(func(m): return not m.is_empty())
	if trying == 1:
		fx.try_out()
		if rocks != null:
			rocks.try_out(camera, true)
		zoom.set_blur(0.0001, 0.0, 1.0)
		backdrop.visible = true
		for m in men:
			m.was = m.spot.visible
			m.spot.visible = true
			for x in m.meshes:
				x[0].material_override = ghost_mat()
	# 60: the picture is hidden or has no size
	if trying < 4 or trying < 60 and not fx.tried():
		return false
	if not fx.tried():
		print("the effects were not drawn ahead: ",
				"their programs failed" if fx.pass_.lines.is_empty() else "too slow")
	stop_trying()
	return true

## everything as it was before try_effects(), also when that is left halfway
func stop_trying() -> void:
	if trying == 0:
		return
	if fx != null:
		fx.stop_trying()
	zoom.set_blur(0.0, 0.0, 1.0)
	backdrop.visible = not stage_on
	if rocks != null:
		rocks.try_out(camera, false)
	for m in crew.values().filter(func(m): return not m.is_empty()):
		if not m.has("was"):
			continue
		m.spot.visible = m.was
		m.erase("was")
		for x in m.meshes:
			x[0].material_override = ghost_mat() if m.get("ghost", false) else null
	trying = 0

## A new match on the same stage: everybody goes who is not in it. models = the numbers of all who are, their second
## forms and scene models too (names/NNN.json); keys = their places in crew. A second figure (prop...) stays while its
## model is in the match.
func let_go(keys: Array, models: Array) -> void:
	preload("res://colours.gd").stone_shaders.clear()   # it holds the shaders of whoever was stone
	var gone := crew.keys().filter(func(k):
		return not keys.has(k) and not (k.begins_with("prop") and models.has(k.get_slice(":", 1))))
	if gone.is_empty():
		return
	listed.clear()
	clones.clear()
	scene_models.clear()
	var mats := {}
	var folders := {}
	for k in gone:
		var m: Dictionary = crew[k]
		crew.erase(k)
		if m.is_empty():
			continue
		folders[m.from] = true
		for x in m.meshes:
			for i in x[0].mesh.get_surface_count() if x[0].mesh else 0:
				mats[x[0].mesh.surface_get_material(i)] = true
		m.spot.queue_free()
	for m in crew.values():
		if not m.is_empty():
			folders.erase(m.from)
	for s in mats:
		if s and s.has_meta("textures"):
			for f: String in s.get_meta("textures").values():
				for from: String in folders:
					for set_of in 10:   # the usual pictures and those of the other sets of colours
						tex_cache.erase(from + (f if set_of == 0 else "../textures_%d/%s" % [set_of, f]))
	# these lists give the materials light and brightness; what is left in them would never be freed
	game_mats = game_mats.filter(func(s): return not mats.has(s))
	lit_mats = lit_mats.filter(func(s): return not mats.has(s))
	light_mats.assign(light_mats.filter(func(s): return not mats.has(s)))
	bright_for = -1
	print("left the match: ", " ".join(gone))

func _make_zoom() -> void:
	zoom = preload("res://zoom_blur.gd").new()
	if picture:
		picture.scene.add_child(zoom)
		picture.scene.size_changed.connect(zoom.fit)
		zoom.fade.reparent(picture, false)
		zoom.fade.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	else:
		add_child(zoom)

func _make_fx() -> void:
	if fx == null:
		fx = preload("res://live_fx.gd").new()
		fx.remaster = remaster
		fx.dir = FX + "effects/"
		fx.point = body_point
		fx.point_way = body_way
		fx.scene_models = scene_models
		fx.clones = clones
		add_child(fx)

func _make_backdrop() -> void:
	if backdrop == null:
		backdrop = preload("res://backdrop.gd").new()
		add_child(backdrop)
	if backdrop.streak == null and fx != null:
		backdrop.streak = fx.picture(91)

## Where a body point of the effect files is (their own numbers, "" = none); who = place in the block's list
const POINTS := ["NULL", "RESERVE", "WAIST", "SPINE3", "NECK", "HEAD", "THIGH_L", "THIGH_R", "CLANK_L", "CLANK_R",
		"TOE1_L", "TOE1_R", "TOE2_L", "TOE2_R", "SHOULDER_L", "SHOULDER_R", "ELBOW_L", "ELBOW_R", "WRIST_L",
		"WRIST_R", "EFFECT_L", "EFFECT_R", "TAIL_01", "TAIL_02", "TAIL_03", "TAIL_04", "TAIL_05", "TAIL_06",
		"THROW", "UTILITY_01", "UTILITY_02", "UTILITY_03", "EQUIPMENT_01", "", "EYEBALL_02_R", "EYEBALL_02_L",
		"OPTION_01", "OPTION_02", "OPTION_03", "OPTION_04", "OPTION_05", "OPTION_06", "OPTION_07", "OPTION_08",
		"OPTION_09", "OPTION_10", "OPTION_11", "OPTION_12", "OPTION_13", "OPTION_14", "OPTION_15", "OPTION_16",
		"OPTION_17", "OPTION_18", "OPTION_19", "OPTION_20", "OPTION_21", "OPTION_22", "OPTION_23", "OPTION_24",
		"OPTION_25", "OPTION_26", "OPTION_27", "OPTION_28", "OPTION_29", "OPTION_30", "OPTION_31", "OPTION_32",
		"OPTION_30_R", "OPTION_31_R", "OPTION_32_R", "OPTION_33_R", "OPTION_34_R", "OPTION_35_R", "OPTION_36_R",
		"OPTION_37_R", "OPTION_38_R", "OPTION_39_R", "OPTION_40_R", "OPTION_41_R", "OPTION_42_R", "OPTION_43_R",
		"OPTION_44_R", "OPTION_45_R", "OPTION_45_L", "OPTION_33", "OPTION_34", "OPTION_35", "OPTION_36",
		"OPTION_37", "OPTION_38", "OPTION_39", "OPTION_40", "OPTION_41", "OPTION_42", "OPTION_43", "OPTION_44",
		"OPTION_45", "", "UTILITY_05"]

var listed := []
const CLONE := 2000   # for body_point(): CLONE + its place in clones
var clones := []   # number and model of each second figure of a fighter that is out (Naruto's clones)
var scene_models := {}   # number of a character -> its scene model, when one is out

## who a body point belongs to: a place in the block's list, or SCENE + number of a character = its scene model (Hiei's
## dragon, whose fire hangs on the dragon's own bones)
const SCENE := 1000

func _who(who: int) -> Dictionary:
	if who >= SCENE:
		if who >= CLONE:
			return clones[who - CLONE][1] if who - CLONE < clones.size() else {}
		return scene_models.get(who - SCENE, {})
	return listed[who] if who >= 0 and who < listed.size() else {}

func body_point(who: int, n: int) -> Vector3:
	var m := _who(who)
	if m.is_empty():
		return Vector3.INF
	var k: int = m.sk.find_bone(POINTS[n]) if n < POINTS.size() and POINTS[n] != "" else -1
	return m.sk.global_transform * m.sk.get_bone_global_pose(k).origin if k >= 0 else m.spot.global_position

## the way a body point points (its z), zero = not known
func body_way(who: int, n: int) -> Vector3:
	var m := _who(who)
	if m.is_empty() or n >= POINTS.size() or POINTS[n] == "":
		return Vector3.ZERO
	var k: int = m.sk.find_bone(POINTS[n])
	return (m.sk.global_basis * m.sk.get_bone_global_pose(k).basis.z).normalized() if k >= 0 else Vector3.ZERO

## the game's matrices (its bone order, x the other way round) as poses of our skeleton: each bone relative to its
## parent
## The game's loose cloth leaves some matrices skewed (Seiya's hip guards: OPTION_41, 45, 47, 49), which a Skeleton3D
## pose cannot hold: it keeps turning, size and place only. So a child is worked out from what the skeleton really makes
## of its parent (else a nearly flat skewed parent blew the child up: the long blade beside Seiya on the results
## screen), and the skewed ones themselves are put right after the skeleton's own update.
func set_bones(m: Dictionary, block: PackedByteArray, offset: int, count: int) -> void:
	var provider: Object = source.get_object() if source.is_valid() else null
	var game: Object = provider.get("game") if provider != null else null
	if game != null and game.has_method("set_bones"):
		m.skew = game.set_bones(block, offset, count, m.sk, m.map, m.up)
		if not m.skew.is_empty() and not RenderingServer.frame_pre_draw.is_connected(put_skewed):
			RenderingServer.frame_pre_draw.connect(put_skewed)
		return
	# Saved blocks and projects without the extension.
	m.erase("skew")
	if count <= 0 or count > 256 or count != m.map.size() or count != m.up.size() or offset < 0 \
			or offset % 4 != 0 or offset > block.size() - count * 48 or not is_instance_valid(m.sk):
		return
	var bones: int = m.sk.get_bone_count()
	for i in count:
		if m.map[i] >= bones or m.up[i] < -1 or m.up[i] >= i:
			return
	var f := block.slice(offset, offset + count * 48).to_float32_array()
	var g: Array[Transform3D] = []
	g.resize(m.map.size())
	var skew := []
	for i: int in m.map.size():
		var k: int = i * 12
		var x := Vector3(f[k], -f[k + 1], -f[k + 2])
		var y := Vector3(-f[k + 3], f[k + 4], f[k + 5])
		var z := Vector3(-f[k + 6], f[k + 7], f[k + 8])
		var t := Transform3D(x, y, z, Vector3(-f[k + 9], f[k + 10], f[k + 11]))
		if m.map[i] < 0:
			g[i] = t
			continue
		# a part the game hides by giving its bone no size: Godot can't take a turn out of that, 1 mm for 1 m is as good
		if minf(x.length(), minf(y.length(), z.length())) < 0.001:
			t.basis = Basis.IDENTITY.scaled(Vector3.ONE * 0.001)
		elif absf(x.dot(y)) + absf(x.dot(z)) + absf(y.dot(z)) > 0.01:
			skew.append(m.map[i])
			skew.append(t)
			var a := x.normalized()
			var c := a.cross(y).normalized()
			if c.length() > 0.5:
				t.basis = Basis(a * x.length(), c.cross(a) * y.length(), c * z.length())
			else:
				t.basis = Basis.IDENTITY
		g[i] = t
		m.sk.set_bone_pose(m.map[i], g[m.up[i]].affine_inverse() * t if m.up[i] >= 0 else t)
	m.skew = skew
	if not RenderingServer.frame_pre_draw.is_connected(put_skewed):
		RenderingServer.frame_pre_draw.connect(put_skewed)

func put_skewed() -> void:
	for k in crew:
		var m: Dictionary = crew[k]
		if m.is_empty() or not m.has("skew") or not m.spot.visible or m.skew.is_empty():
			continue
		# every skin of the fighter: its number on the graphics card, and bone -> its places in it
		if not m.has("skins"):
			m.skins = []
			var known := {}
			for x in m.meshes:
				var r: SkinReference = x[0].get_skin_reference()
				if r == null or known.has(r.get_skeleton()):
					continue
				known[r.get_skeleton()] = true
				var s: Skin = r.get_skin()
				var at := {}
				for b in s.get_bind_count():
					var n: int = m.sk.find_bone(s.get_bind_name(b)) if s.get_bind_name(b) != &"" else s.get_bind_bone(b)
					if not at.has(n):
						at[n] = []
					at[n].append([b, s.get_bind_pose(b)])
				m.skins.append([r.get_skeleton(), at])
		# Alternating bone numbers and original transforms, in game order.
		for q in m.skins:
			for j in m.skew.size() / 2:
				var bone: int = m.skew[2 * j]
				if not q[1].has(bone):
					continue
				var pose: Transform3D = m.skew[2 * j + 1]
				for b in q[1][bone]:
					RenderingServer.skeleton_bone_set_transform(q[0], b[0], pose * b[1])

## a fighter too close to the camera: the game draws one flat grey shape (128 of 255, strength 128 of 255), every pixel
## once
var ghost_m: ShaderMaterial

## left out of the small light picture the glow is made from: 0.5 is a very bright light there and the whole screen
## turned white
func ghost_mat() -> ShaderMaterial:
	if ghost_m == null:
		ghost_m = ShaderMaterial.new()
		ghost_m.shader = Shader.new()
		ghost_m.shader.code = "shader_type spatial;\nrender_mode unshaded, blend_mix, cull_back, depth_draw_never, shadows_disabled;\nstencil_mode read, write, compare_not_equal, 77;\nvoid fragment() { if ((CAMERA_VISIBLE_LAYERS & (1u << 19u)) == 0u) discard; ALBEDO = vec3(0.502); ALPHA = 0.502; }"
	return ghost_m

const LEFT := 1 << 14   # seen in the left half of a split screen only
const RIGHT := 1 << 15   # in the right one
const SCREEN_LEFT := 1 << 12   # the same for parts that are not in the light pictures (SCREEN)
const SCREEN_RIGHT := 1 << 13

## left, right = the grey shape instead of the fighter in this half of a split screen; without one both are the same.
## In one half only: his own meshes are left to the other half, and twins of them with the grey shape are in this one
func haunt(m: Dictionary, left: bool, right: bool) -> void:
	var now := int(left) | int(right) << 1
	# layers 0: the match is being prepared and nothing is to be seen yet
	if now != m.get("haunted", 0) and not m.meshes.any(func(x): return x[0].layers == 0):
		m.haunted = now
		m.ghost = now == 3
		if now in [1, 2] and not m.has("twins"):
			m.twins = []
			for x in m.meshes:
				var t: MeshInstance3D = x[0].duplicate(0)
				for c in t.get_children():
					c.free()
				t.material_override = ghost_mat()
				x[0].get_parent().add_child(t)
				m.twins.append([t, x[0], x[0].layers])
		for x in m.meshes:
			x[0].material_override = ghost_mat() if now == 3 else null
		for t in m.get("twins", []):
			if now in [0, 3]:
				t[1].layers = t[2]
			elif t[2] == SCREEN:
				t[1].layers = SCREEN_RIGHT if now == 1 else SCREEN_LEFT
			else:
				t[1].layers = RIGHT if now == 1 else LEFT
			t[0].layers = LEFT if now == 1 else RIGHT

var second := {}   # how many bones the second form's own model has; -1 = there is none

func second_bones(num: String) -> int:
	if not second.has(num):
		var f := "res://names/%s_1.json" % num
		second[num] = JSON.parse_string(FileAccess.get_file_as_string(f)).bones.size() if FileAccess.file_exists(f) \
				else -1
	return second[num]

## has the model file of a character read on a thread; asked again until it is true = it is there
func read_man(num: String) -> bool:
	var model := model_of(num)
	if model == "":
		return true
	read_ahead(model)
	return is_read(model)

func model_of(num: String) -> String:
	if not first_look.has(num):
		var f := "res://names/" + num + ".json"
		first_look[num] = JSON.parse_string(FileAccess.get_file_as_string(f)).model if FileAccess.file_exists(f) else ""
	return first_look[num]

var first_look := {}   # number of a character -> its model

## What the model file says of single meshes. both_sides: only these (skirts, scarves, hats) are drawn from both sides,
## all others from the outside: it matters where the camera gets inside one, as with Madara's meteor. no_cast, no_shade:
## they throw no shadow, or none falls on them (that meteor, the big arms and figures of Ultimate Attacks).
var share_line := RegEx.create_from_string("lit_share = [^;]*;")

func mesh_rules(meshes: Array, n: Dictionary) -> void:
	for x in meshes:
		if x[1] in n.no_cast:
			x[0].cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		for k in x[0].mesh.get_surface_count():
			var m := x[0].mesh.surface_get_material(k) as ShaderMaterial
			if m == null or m.shader == null:
				continue
			var code: String = m.shader.code
			if x[1] not in n.both_sides:
				code = code.replace("cull_disabled", "cull_back")
			if x[1] in n.no_shade:
				code = share_line.sub(code, "lit_share = 1.0;", true)
			if code == m.shader.code:
				continue
			if not shared_shaders.has(code):
				var sh := Shader.new()
				sh.code = code
				shared_shaders[code] = sh
			m.shader = shared_shaders[code]

func make_man(num: String) -> Dictionary:
	var f := "res://names/" + num + ".json"
	if not FileAccess.file_exists(f):
		print("no model for character ", num)
		return {}
	var n: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(f))
	var m := add_man(n.model)
	if m.is_empty():
		return m
	var done := {}
	if not DirAccess.dir_exists_absolute(FX + "fighters/_shaders"):
		share(m.spot, "", done)
	if n.has("both_sides"):
		mesh_rules(m.meshes, n)
	print(n.model, ": ", done.size(), " materials, shaders with the stage's now ", shared_shaders.size())
	m.packs = n.packs
	m.map = PackedInt32Array()
	m.up = PackedInt32Array()
	for b in n.bones:
		m.map.append(m.sk.find_bone(b))
	for i in m.map:
		# not find(-1) for a root: that is the first bone the skeleton does not have
		var parent: int = m.sk.get_bone_parent(i) if i >= 0 else -1
		m.up.append(m.map.find(parent) if parent >= 0 else -1)
	return m

## The parts the game itself draws now: a bit for every node of the model file; a mesh shows when its node and all above
## it do. false = the block does not have them, then the rules of parts.json count
func show_parts(m: Dictionary, b: PackedByteArray, i: int) -> bool:
	var count := b.decode_u32(PROPS - 160 + 4 * i) if b.size() >= MORE and m.parts.has("nodes") else 0
	if count == 0 or count != m.parts.nodes.size():
		m.erase("bits")   # the caller sets the parts now: what the game shows must be set anew when it comes back
		return false
	var bits := b.slice(PROPS - 128 + 16 * i, PROPS - 112 + 16 * i)
	if bits == m.get("bits"):
		return true
	m.bits = bits
	if not m.has("above"):
		# a mesh is called like its node with ":material" behind it: "|" finds the nodes above it, ":" its own
		m.above = m.meshes.map(func(x): return range(count).filter(func(k):
			return (x[1] + "|").begins_with(m.parts.nodes[k] + "|") or x[1].begins_with(m.parts.nodes[k] + ":")))
	for k in m.meshes.size():
		var on: bool = not m.parts.shadow_only.any(func(s): return m.meshes[k][1].begins_with(s))
		for q in m.above[k]:
			on = on and bits[q >> 3] >> (q & 7) & 1 == 1
		m.meshes[k][0].visible = on
	return true

## The models that only a scene or an Ultimate Attack brings beside the fighters (Madara's meteor): names/NNN_ult.json,
## whose = the number in the motion's name
var scene_bones := {}   # number of a character -> how many bones its scene model has, 0 = it has none

## the fighter in the match who has a scene model with that many bones
func _whose(b: PackedByteArray, bones: int) -> String:
	for i in b.decode_s32(24):
		var num := "%03d" % b.decode_s32(112 + 96 * i + 8)
		if not scene_bones.has(num):
			var f := "res://names/" + num + "_ult.json"
			scene_bones[num] = JSON.parse_string(FileAccess.get_file_as_string(f)).bones.size() if FileAccess.file_exists(
					f) else 0
		if scene_bones[num] == bones:
			return num
	return ""

var usual := {}   # number of a character -> how many bones his usual model has

func own_bones(num: String) -> int:
	if not usual.has(num):
		var f := "res://names/" + num + ".json"
		usual[num] = JSON.parse_string(FileAccess.get_file_as_string(f)).bones.size() if FileAccess.file_exists(f) \
				else 0
	return usual[num]

func show_props(b: PackedByteArray, seen: Dictionary) -> void:
	scene_models.clear()
	clones.clear()
	for i in clampi(b.decode_s32(PROPS), 0, 3):
		var o := PROPS + 16 + 112 * i
		var file := b.slice(o + 64, o + 112).get_string_from_ascii()
		var n := b.decode_u32(o + 4)
		var own := file.substr(5, 3)
		if not own.is_valid_int():   # Hiei's dragon: anim_fire_in_bake names nobody
			own = _whose(b, n)
		# a thing the fighter brings in the match itself (Kusuo's rocks): the second model of his files
		var thing := n == second_bones(own) and _whose(b, n) != own
		if own == "":
			continue
		# a second figure of the fighter himself (Naruto's clones) is his usual model once more
		if thing:
			own += "_1"
		elif n != own_bones(own) or _whose(b, n) == own:
			own += "_ult"
		var key := "prop%d:%s" % [i, own]
		if not crew.has(key):
			crew[key] = make_man(own)
		var m: Dictionary = crew[key]
		if m.is_empty() or n != m.map.size():
			continue
		seen[key] = true
		if own.ends_with("_ult"):
			scene_models[int(own)] = m
		else:
			clones.append([own.left(3), m, b.decode_u32(o)])
		m.spot.visible = true
		var f := b.slice(o + 16, o + 64).to_float32_array()
		m.spot.transform = Transform3D(Vector3(f[0], -f[1], -f[2]), Vector3(-f[3], f[4], f[5]),
				Vector3(-f[6], f[7], f[8]), Vector3(-f[9], f[10], f[11]))
		var at := PROPS + 352 + i * 12288
		set_bones(m, b, at, n)
		# parts.json has the first 28 letters of a motion of the match, name and length of one of a scene
		var a := file.substr(9).trim_suffix(".mb")
		a = a.left(28) if thing else a + " " + str(int(b.decode_float(o + 12)))
		for x in m.meshes:
			x[0].visible = visible_part(m.parts, x[1], a, b.decode_float(o + 8))

## The rocks and craters of hard hits: models of the stage with a motion each (stage_rocks.py makes them)
var rocks: Node3D

func _make_rocks() -> void:
	if rocks == null:
		rocks = load("res://stage_rocks.gd").new()
		add_child(rocks)
		rocks.start(self, rocks_folder())
		if dir.ends_with("p"):   # a smaller stage's breaking parts go by the numbers of the full one
			rocks.small = small_stage().get("parts", [])

func rocks_folder() -> String:
	return OS.get_environment("ROCKS") if OS.get_environment("ROCKS") != "" else dir.get_base_dir().path_join("rocks")

func show_rocks(b: PackedByteArray) -> void:
	_make_rocks()
	rocks.show_all(b, ROCKS, BREAKS if b.size() >= BREAKS + 16 + 80 * rocks.ROOM else -1)

## The motions of Ultimate Attack scenes have no number, only a name (anim_028_gintoki_31_05_rush.mb); parts.json has
## what they show under the name and the length
func scene_motion(b: PackedByteArray, i: int) -> String:
	if b.size() < ALL:
		return ""
	var o := ALL - 384 + 48 * i
	return "%s %d" % [b.slice(o, o + 48).get_string_from_ascii().trim_prefix("anim_").trim_suffix(".mb").substr(4),
			int(b.decode_float(112 + 96 * i + 28))]

## packs of a Support with the same number of motions are told apart by the motion's length
func motion_name(m: Dictionary, num: int, count: int, length: float, support: bool) -> String:
	var k := str(num)
	var maybe := ""
	for p in m.packs:
		if int(p.count) != count or p.support != support or not p.names.has(k):
			continue
		if absf(float(p.lengths.get(k, -9.0)) - length) < 0.6:
			return p.names[k]
		if maybe == "":
			maybe = p.names[k]
	return maybe

## LINEUP=028_gintoki,... AT="x,z,turn" (game axes): fighters side by side in the standing motion, one picture
## OUT/lineup.png
func lineup(models: PackedStringArray) -> void:
	var at := OS.get_environment("AT").split_floats(",")
	var turn := at[2]
	var side := Vector3(cos(turn), 0, sin(turn))
	var front := Vector3(-sin(turn), 0, cos(turn))
	var mid := Vector3(-at[0], 0, at[1])
	for i in models.size():
		var m := add_man(models[i])
		m.spot.position = mid + side * (i - (models.size() - 1) / 2.0) * 1.3
		m.spot.rotation.y = -turn
		var a := ""
		for q in m.ap.get_animation_list():
			if q.ends_with("00_00_stand"):
				a = q
		m.ap.play(a)
		m.ap.seek(0.4, true)
		m.sk.set_bone_pose_position(0, m.sk.get_bone_rest(0).origin)
		for x in m.meshes:
			x[0].visible = visible_part(m.parts, x[1], a, 12.0)
	camera.fov = 60.0
	camera.look_at_from_position(mid + front * 4.2 + Vector3(0, 1.5, 0), mid + Vector3(0, 1.0, 0))
	await expose(game_mats)
	for i in 6:
		await get_tree().process_frame
	await RenderingServer.frame_post_draw
	get_viewport().get_texture().get_image().save_png(OS.get_environment("OUT") + "/lineup.png")
	get_tree().quit()
