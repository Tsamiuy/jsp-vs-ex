# The game runs inside Godot, and Godot draws the match from the live link with the converted stage and fighters (live_play.gd).
# F10: the game's own picture and back. Outside a fight, and on stages that are not converted, the game's picture is shown.
extends "res://runtime_play.gd"

var live: Node3D
var live_stage := -1
var want_live := true
var showing := false
var block := PackedByteArray()
var exposed := false
var rd := false          # GODOT_RD=1: Godot also draws the game's own picture, and in a fight only its health bars and text, laid over our scene
var on_top := CanvasItemMaterial.new()
var whole: Material

func _ready() -> void:
	super()
	rd = cfg.get("env", {}).get("GODOT_RD", "0") == "1" and game != null and game.has_method("set_hud_only")
	whole = view.material
	on_top.blend_mode = CanvasItemMaterial.BLEND_MODE_PREMULT_ALPHA

func newest() -> PackedByteArray:
	return block

var last_pass := 0
var missed := 0

func _process(d: float) -> void:
	var now := Time.get_ticks_msec()
	if live and last_pass and now - last_pass > 300:
		say("a wait of %d ms" % [now - last_pass])
	last_pass = now
	super(d)
	RenderingServer.render_loop_enabled = fresh or not showing   # the stage's moving shaders ask for a new picture on every pass: draw once per game picture
	if not game or not game.has_started() or game.has_ended() or not fresh:
		return
	var newer: PackedByteArray = game.live_block()
	if newer.size() >= 1024 or missed > 30:
		block = newer
		missed = 0
	else:
		missed += 1            # the game was writing it at this moment: the last one still counts, or the scene drops out for one picture
	var fight := block.size() >= 1024 and block.decode_u32(0) == 0x314B4C4A and block.decode_s32(16) != 0
	if fight and want_live and live_stage != block.decode_s32(20):
		if first_shaders(block.decode_s32(20)):     # every shader text by itself first, so the game goes on in between; then the stage is quick
			build(block.decode_s32(20))
	if live and not steps_done:
		if fight:
			prepare()
		else:
			note.visible = false           # the fight ended first: go on in the next one
	var ready_live := fight and want_live and live != null and steps_done
	if rd:
		game.set_hud_only(ready_live)
		ready_live = game.picture_is_hud()       # the picture that is up now, not the one asked for: a whole picture (pause, a fight's end) is shown alone
		view.material = on_top if ready_live else whole
	show_live(ready_live)
	if live and live.zoom: live.zoom.layer = -1      # over the 3D picture, under the game's health bars and text
	if showing:
		if not exposed:
			exposed = true
			say("live scene: first picture")
		glow()

# The edge glow of a fighter (Sage Mode and others): four numbers a fighter in the block (glue/live_link.h, glow) in place of m_rim on all the materials.
func glow() -> void:
	for i in mini(live.listed.size(), 6):
		var m: Dictionary = live.listed[i]
		if m.is_empty(): continue
		var v := Vector4(block.decode_float(896 + 16 * i), block.decode_float(900 + 16 * i), block.decode_float(904 + 16 * i), block.decode_float(908 + 16 * i))
		if v == m.get("glow", Vector4()): continue
		if not m.has("rims"):
			m.rims = {}
			for x in m.meshes:
				for s in x[0].mesh.get_surface_count():
					var mat: Material = x[0].get_active_material(s) if not x[0].material_override else (x[0].get_surface_override_material(s) if x[0].get_surface_override_material(s) else x[0].mesh.surface_get_material(s))
					while mat:
						if mat is ShaderMaterial: m.rims[mat] = mat.get_shader_parameter("m_rim")
						mat = mat.next_pass
			say("live scene: glow on fighter %d, %d materials, %s" % [i, m.rims.size(), v])
		m.glow = v
		for mat in m.rims: mat.set_shader_parameter("m_rim", v if v != Vector4() else m.rims[mat])

# The first time, Godot has to build the shaders of a stage and its fighters. All at once that stopped the game for up to 100 s, so the
# scene is let into the picture in small steps, one new shader at a time, under the game's own picture, with the count on screen.
var steps := []            # [[shaders], [[node, layers], ...]]
var steps_done := true
var step := 0
var step_at := 0
var prep_from := 0
var longest := 0
var late := false          # the fighters are in
var note: Label

func message(t: String) -> void:
	if note == null:
		note = Label.new()
		add_child(note)
		note.set_anchors_and_offsets_preset(Control.PRESET_CENTER_TOP)
		note.grow_horizontal = Control.GROW_DIRECTION_BOTH
		note.offset_top = 110
		var box := StyleBoxFlat.new()
		box.bg_color = Color(0, 0, 0, 0.75)
		box.set_content_margin_all(10)
		note.add_theme_stylebox_override("normal", box)
		note.add_theme_font_size_override("font_size", 20)
	note.text = t
	note.visible = true

func shaders_of(n: GeometryInstance3D) -> Array:
	var mats := [n.material_override, n.material_overlay]
	if n is MeshInstance3D and n.mesh:
		for i in n.mesh.get_surface_count():
			mats.append(n.get_active_material(i))
	elif n is MultiMeshInstance3D and n.multimesh and n.multimesh.mesh:
		for i in n.multimesh.mesh.get_surface_count():
			mats.append(n.multimesh.mesh.surface_get_material(i))
	elif n is GPUParticles3D:
		mats.append(n.process_material)
	var r := []
	for m: Material in mats:
		while m:
			var k: Variant = m.shader if m is ShaderMaterial else m
			if k and not r.has(k):
				r.append(k)
			m = m.next_pass
	return r

func prepare() -> void:
	if not late:
		for i in block.decode_s32(24):         # one fighter a pass, Supports too although they are not called yet
			var o := 112 + 96 * i
			var key := "%d:%03d" % [block.decode_s32(o), block.decode_s32(o + 8)]
			if not live.crew.has(key):
				var t := Time.get_ticks_msec()
				live.crew[key] = live.make_man("%03d" % block.decode_s32(o + 8))
				if not live.crew[key].is_empty():
					live.crew[key].spot.visible = false
				say("live scene: fighter %s in %d ms" % [key, Time.get_ticks_msec() - t])
				message("Godot is loading the fighters (%d of %d). You can play on in the game's own picture." % [i + 1, block.decode_s32(24)])
				return
		late = true
		var t1 := Time.get_ticks_msec()
		live.show_block(block)
		say("live scene: posed in %d ms" % (Time.get_ticks_msec() - t1))
		var seen := {}
		var free := []
		for n: GeometryInstance3D in live.find_children("*", "GeometryInstance3D", true, false):
			var fresh_ones := shaders_of(n).filter(func(k): return not seen.has(k))
			for k in fresh_ones:
				seen[k] = true
			if fresh_ones.is_empty():
				free.append([n, n.layers])
			else:
				steps.append([n, n.layers])
			n.layers = 0
		steps.append(free)
		say("live scene: %d shaders in %d steps, prepared after %d ms" % [seen.size(), steps.size(), Time.get_ticks_msec() - prep_from])
		step_at = Time.get_ticks_msec()
		built_at = step_at
		return
	if get_viewport().disable_3d:              # Godot's helper threads build in the background now; drawing at once would wait for all of them
		var n := pipelines()
		if n != built:
			built = n
			built_at = Time.get_ticks_msec()
			message("Godot is preparing this stage (%d parts ready). You can play on in the game's own picture." % n)
		if Time.get_ticks_msec() - built_at < 1000 and Time.get_ticks_msec() - step_at < 90000:
			return
		say("live scene: background work quiet after %d ms, %d pipelines" % [Time.get_ticks_msec() - step_at, n])
		get_viewport().disable_3d = false      # drawn under the game's picture from here on
		step_at = Time.get_ticks_msec()
		return
	var took := Time.get_ticks_msec() - step_at
	longest = maxi(longest, took)
	if took > 200: say("live scene: step %d took %d ms, %d pipelines" % [step, took, pipelines()])
	step_at = Time.get_ticks_msec()
	if step >= steps.size():
		steps_done = true
		note.visible = false
		say("live scene: ready after %d ms, longest step %d ms" % [Time.get_ticks_msec() - prep_from, longest])
		return
	for more in (4 if took < 30 else 1):
		if step < steps.size():
			for s in ([steps[step]] if steps[step].size() and steps[step][0] is Node else steps[step]):
				if is_instance_valid(s[0]):
					s[0].layers = s[1]
			step += 1
	message("Godot is preparing this stage: %d of %d. You can play on in the game's own picture." % [step, steps.size()])

var built := 0
var built_at := 0

func pipelines() -> int:
	var n := 0
	for k in [RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_MESH, RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_SURFACE, RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_DRAW]:
		n += RenderingServer.get_rendering_info(k)
	return n

func build(n: int) -> void:
	live_stage = n
	prep_from = Time.get_ticks_msec()
	steps = []
	step = 0
	late = false
	longest = 0
	steps_done = false
	exposed = false
	if live:
		live.queue_free()
		live = null
	if not FileAccess.file_exists("res://stage%02d/scene.json" % n):
		say("live scene: stage %d is not converted, the game's own picture stays" % n)
		if note: note.visible = false
		return
	OS.set_environment("STAGE", "res://stage%02d" % n)
	var t0 := Time.get_ticks_msec()
	live = load("res://live_play.tscn").instantiate()
	live.source = newest
	add_child(live)
	move_child(live, 0)
	say("live scene: stage %d built in %d ms" % [n, Time.get_ticks_msec() - t0])
	showing = true
	show_live(false)

func show_live(on: bool) -> void:
	if on == showing:
		return
	showing = on
	view.visible = rd or not on
	if not on and live and live.zoom:
		live.zoom.visible = false          # else the blur of the last moment stays over the results and the menus
	get_viewport().disable_3d = not on
	if live:
		live.process_mode = Node.PROCESS_MODE_INHERIT if on else Node.PROCESS_MODE_DISABLED
		for v in live.find_children("*", "SubViewport", true, false):   # the light picture is not drawn either while the game's picture is up
			v.render_target_update_mode = SubViewport.UPDATE_ALWAYS if on else SubViewport.UPDATE_DISABLED

func _input(event: InputEvent) -> void:
	if event is InputEventKey and event.keycode == KEY_F10:
		if event.pressed and not event.echo:
			want_live = not want_live
		return
	super(event)

## stage_view.gd keeps every shader under its file's name on the window (shader_file() there): what is put there first is only taken later
var square := QuadMesh.new()
var wearers: Node3D
var many := 1             # shaders a pass: more while they come out of the store, one while they are built
var by_text := RegEx.create_from_string("^[0-9a-f]{12}")
func first_shader(path: String) -> void:
	var root := get_tree().root
	if not root.has_meta("shaders"): root.set_meta("shaders", {})
	var kept: Dictionary = root.get_meta("shaders")
	var n := path.get_file() if by_text.search(path.get_file()) else path
	if not kept.has(n): kept[n] = load(path.simplify_path())
	var m := ShaderMaterial.new()      # Godot only builds a shader when something wears it: a small square does, out of sight
	m.shader = kept[n]
	var one := MeshInstance3D.new()
	one.mesh = square
	one.material_override = m
	wearers.add_child(one)

var texts := []            # files still to do for the stage and the fighters of this fight
var texts_for := -1
var texts_all := 0
var texts_from := 0

## Hands Godot the shader texts of the stage and of the fighters, some milliseconds a pass. true = all are in.
func first_shaders(n: int) -> bool:
	if texts_for != n:
		texts_for = n
		texts_from = Time.get_ticks_msec()
		text_at = texts_from
		many = 1
		longest_text = 0
		if is_instance_valid(wearers): wearers.queue_free()
		wearers = Node3D.new()
		add_child(wearers)
		texts = stage_texts("res://stage%02d" % n)
		for i in block.decode_s32(24):
			for f in fighter_texts("%03d" % block.decode_s32(112 + 96 * i + 8)):
				if not texts.has(f): texts.append(f)
		texts_all = texts.size()
		message("Godot is loading this stage. You can play on in the game's own picture.")
		return false
	var now := Time.get_ticks_msec()
	var took := now - text_at              # the last pass with Godot's drawing in it: that is where the building happens
	text_at = now
	longest_text = maxi(longest_text, took)
	many = clampi(many * 2, 1, 16) if took < 60 else maxi(many / 2, 1)
	for k in many:
		if not texts.is_empty(): first_shader(texts.pop_back())
	message("Godot is loading this stage: %d of %d. You can play on in the game's own picture." % [texts_all - texts.size(), texts_all])
	if not texts.is_empty(): return false
	texts_for = -1
	wearers.queue_free()
	say("live scene: %d shader files, %d texts so far, in %d ms, longest %d ms" % [texts_all, get_tree().root.get_meta("shaders", {}).size(), Time.get_ticks_msec() - texts_from, longest_text])
	return true

var longest_text := 0
var text_at := 0

## the same choice as get_mat in stage_view.gd; a file it misses is only built later, with the stage
func stage_texts(at: String) -> Array:
	var out := []
	var scene = JSON.parse_string(FileAccess.get_file_as_string(at + "/scene.json"))
	if not scene is Dictionary: return out
	var names: Dictionary = scene.get("shader_files", {})
	for rec in scene["meshes"] + scene.get("far_meshes", []):
		var m = scene["materials"].get(rec.get("material")) if rec is Dictionary else null
		if m == null or m["shader"] == null: continue
		var sf: String = m["shader"]
		if rec.has("blend") and m.get("shader_blend") != null: sf = m["shader_blend"].replace("%s", str(rec["blend"]))
		elif rec.has("receiver") and not rec.has("blend") and m.get("shader_us") != null: sf = m["shader_us"]
		if int(rec.get("caster", 0)) == 2: sf = sf.replace(".gdshader", "_cast.gdshader")
		elif rec.has("two_sided"): sf = sf.replace(".gdshader", "_two.gdshader")
		var f: String = at + "/" + names.get(sf, [sf])[0]
		if not out.has(f) and FileAccess.file_exists(f): out.append(f)
	return out

func fighter_texts(num: String) -> Array:
	var out := []
	var n = JSON.parse_string(FileAccess.get_file_as_string("res://names/" + num + ".json")) if FileAccess.file_exists("res://names/" + num + ".json") else null
	if n == null: return out
	var from: String = load("res://play.gd").FX + "fighters/" + n.model
	var info = JSON.parse_string(FileAccess.get_file_as_string(from + "/fighter.json"))
	if not info is Dictionary: return out
	for k in info["materials"]:
		var f: String = from + "/" + info["materials"][k]["shader"]
		if not out.has(f): out.append(f)
	return out
