# The game runs inside Godot, and Godot draws the match from the live link with the converted stage and fighters
# (live_play.gd).
# F10: the game's own picture and back. Outside a fight, and on stages that are not converted, the game's picture is
# shown.
extends "res://runtime_play.gd"

const SplitView := preload("res://split_view.gd")

var live: Node3D
const SMALL := 100   # added to the number of a stage: its smaller form for 2 Players, a folder of its own (stageNNp)
var live_stage := -1
var want_live := true
var showing := false
var block := PackedByteArray()
var exposed := false
# GODOT_RD=1: Godot also draws the game's own picture, and in a fight only its health bars and text, laid over the scene
var rd := false
var asks_other := false   # the game library can tell a picture that is only presented again
var on_top := CanvasItemMaterial.new()
var whole: Material
# LIVE_SPLIT=1: the two halves of a split screen (2 Players) too; else the game's own picture stays there
var split_too := false
var split: Control   # split_view.gd, made for the first split screen
var split_match := false
var split_step := -1   # the step the effects of both halves were last drawn for
var split_due := false   # a new picture came: draw_halves() has not put the halves right for it yet

func _ready() -> void:
	super()
	can_hold = game != null and game.has_method("hold_loading")
	asks_other = game != null and game.has_method("picture_is_other")
	rd = cfg.get("env", {}).get("GODOT_RD", "0") == "1" and game != null and game.has_method("set_hud_only")
	split_too = rd and game.has_method("set_split_live") and cfg.env.get("LIVE_SPLIT", "0") == "1"
	whole = view.material
	on_top.blend_mode = CanvasItemMaterial.BLEND_MODE_PREMULT_ALPHA
	RenderingServer.frame_pre_draw.connect(func(): draw_from = Time.get_ticks_msec())
	RenderingServer.frame_post_draw.connect(func(): draw_to = Time.get_ticks_msec())

# Before the first match with this card, driver, Godot version and these files: the shaders (prepare_shaders.gd).
# LIVE_PREPARE=0: not at all, all: every stage too before the game starts; else the fighters' now and the rest beside
# the menus.
var rest_pause := ""
var rest_later := 0

func before_start() -> void:
	var how: String = cfg.env.get("LIVE_PREPARE", "1")
	if how == "0":
		return
	var p: Node3D = load("res://prepare_shaders.gd").new()
	add_child(p)
	var n: int = p.read(self, how == "all")
	if n > 0:
		var t := Time.get_ticks_msec()
		say("shaders: %d to build before the game starts" % n)
		p.first()
		while not p.on and not stopping:
			await get_tree().process_frame
		while p.on and not stopping:
			await get_tree().process_frame
		if p.on:
			p.finish()
		say("shaders: %d of %d built in %.1f s%s"
				% [n - p.todo.size(), n, (Time.get_ticks_msec() - t) / 1000.0, ", skipped" if p.skip else ""])
	var left: int = p.read(self, true)
	p.free()
	if left > 0 and not stopping:
		rest_pause = ProjectSettings.globalize_path("user://pause_%d" % OS.get_process_id())
		say("shaders: %d more, built beside the menus, process %d"
				% [left, load("res://prepare_shaders.gd").start_rest(rest_pause)])
		get_tree().create_timer(15.0).timeout.connect(drop_override)

## the settings file the other process read at its start; not one the player made
func drop_override() -> void:
	const OVERRIDE := "res://override.cfg"
	if FileAccess.file_exists(OVERRIDE) and "max_threads=4" in FileAccess.get_file_as_string(OVERRIDE):
		DirAccess.remove_absolute(ProjectSettings.globalize_path(OVERRIDE))

## the other process stops for a loading screen and a match, and goes on 3 s after them
func rest(stop: bool) -> void:
	if rest_pause == "":
		return
	var now := Time.get_ticks_msec()
	if stop:
		if rest_later == 0:
			FileAccess.open(rest_pause, FileAccess.WRITE)
		rest_later = now + 3000
	elif rest_later and now > rest_later:
		rest_later = 0
		DirAccess.remove_absolute(rest_pause)

func leave(code: int) -> void:
	leave_marks()
	if rest_pause != "" and FileAccess.file_exists(rest_pause):
		DirAccess.remove_absolute(rest_pause)
	preload("res://play.gd").drop_models()
	super(code)

var views := PackedByteArray()   # the last pictures of the block that could be read
var views_kept := 0

## A step in which the game's cameras could not be read (count 0) shows the split picture of the step before.
func keep_views() -> void:
	const END := SplitView.BLURS + 32
	if block.size() < END:
		return
	if block.decode_s32(SplitView.AT) > 0 or block.decode_s32(16) == 0:
		views = block.slice(SplitView.AT, END) if block.decode_s32(16) else PackedByteArray()
		views_kept = 0
	elif not views.is_empty() and views_kept < 10:
		views_kept += 1
		block = block.slice(0, SplitView.AT) + views + block.slice(END)

## what live_play.gd asks for its block
func newest() -> PackedByteArray:
	return block

var fought := false   # the last block was one of a fight
var last_pass := 0
var missed := 0
var draw_from := 0   # when the last drawing began and ended
var draw_to := 0
var built_before := Vector2i.ZERO

## how many pipelines Godot has built, and how many of them a drawing had to wait for
func built_now() -> Vector2i:
	return Vector2i(pipelines(),
			RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_DRAW))

## where the time of a long pass went: before the drawing (scripts), in the drawing, after it (showing the picture, the
## game, the system)
func say_wait(now: int) -> void:
	var b := built_now() - built_before
	var parts := "no drawing"
	if draw_from >= last_pass and draw_to >= draw_from:
		parts = "%d before the drawing, %d in it, %d after" % [draw_from - last_pass, draw_to - draw_from,
				now - draw_to]
	say("a wait of %d ms (%s; %d pipelines built, %d of them while drawing)" % [now - last_pass, parts, b.x, b.y])

## The numbers are places in ll_block (extension/glue/live_link.h): 0 magic, 16 fight, 20 stage, 24 units, 112 the
## fighters (96 bytes each), 896 glow (not used here: colours.gd has it), 992 load_stage, 1000 load_chr, 1008
## load_colour.
func _process(d: float) -> void:
	var now := Time.get_ticks_msec()
	if live and last_pass and now - last_pass > 300:
		say_wait(now)
	last_pass = now
	built_before = built_now()
	super(d)
	# the stage's moving shaders ask for a new picture on every pass: draw once per game picture. The game presents most
	# pictures twice at 30 a second, and by the second time its block may be a step further already. Shown then, one
	# step would stay for 14 ms and the next for 52; from one new picture to the next it is always 33
	if fresh and showing and asks_other and not game.picture_is_other():
		fresh = false
	RenderingServer.render_loop_enabled = fresh or not showing
	if not game or not game.has_started() or game.has_ended() or not fresh:
		return
	var newer: PackedByteArray = game.live_block()
	if newer.size() >= 1024 or missed > 30:
		block = in_time(newer)
		if not cut.is_empty():
			RenderingServer.render_loop_enabled = false   # the last picture stays up as it is, its bars too
			return
		missed = 0
	else:
		# the game was writing it at this moment: the last one still counts, or the scene drops out for one picture
		missed += 1
	var fight := block.size() >= 1024 and block.decode_u32(0) == 0x314B4C4A and block.decode_s32(16) != 0
	if split_too:
		keep_views()
	if fought and not fight and live:   # the next match on this stage may begin before the scene is shown again
		live.show_block(block)
	fought = fight
	coming = block.decode_s32(992) if not fight and can_hold and block.size() >= 1024 \
			and block.decode_u32(0) == 0x314B4C4A else -1
	# while the game or the scene stood still no time runs here, or the match would be forgotten after a long stall
	known_until += maxi(0, now - looked_at - 1000)
	looked_at = now
	# the character scenes after the title screen come without a loading screen, and the block's stage number is not
	# theirs: the game's picture stays
	if coming >= 0 or (fight and now < known_until):
		known_until = now + 20000
	if can_hold and fight and now >= known_until:
		fight = false
	if (fight or coming >= 0) and want_live:
		get_ready(with_size(block.decode_s32(20) if fight else coming), fight)
	elif note:
		note.visible = false   # the fight ended first: go on in the next one
	hold(coming >= 0 and want_live and not all_ready)
	if game.has_method("scene_shows_stage"):
		leave_out(now, fight and all_ready)
	rest(fight or coming >= 0)
	var two := split_too and SplitView.is_split(block)
	# scenes with one camera (Victory Burst, Ultimate) come in between: the match stays a split one for the renderer, or
	# the first bars before or after them would bring the game's own picture back for seconds
	split_match = fight and (split_match or two)
	# without cameras for longer than keep_views() covers, one view under two sets of bars would be wrong: the game's
	# own picture until they are back
	var lost := split_match and block.decode_s32(SplitView.AT) <= 0
	var ready_live := fight and want_live and live != null and all_ready and not lost
	var halves := ready_live and two
	if rd:
		if split_too:
			game.set_split_live(split_match)
		game.set_hud_only(ready_live)
		# the picture that is up now, not the one asked for: a whole picture (pause, a fight's end) is shown alone
		ready_live = game.picture_is_hud()
		view.material = on_top if ready_live else whole
	show_live(ready_live)
	show_split(ready_live and halves)
	# over the 3D picture, under the game's health bars and text
	if live and live.zoom:
		live.zoom.layer = 1 if live.picture else -1
	if showing:
		if not exposed:
			exposed = true
			say("live scene: first picture")
	count(now, fight)

# One line for the log when a match is over: what the program holds then, and how many pictures a second the 3D scene
# had. Only passes with a new picture come here; pauses and the game's own picture do not count.
var match_number := 0
var second_from := -1
var in_second := 0
var pictures_ := 0
var shown_ms := 0
var slowest := INF

func count(now: int, fight: bool) -> void:
	if fight and showing:
		if second_from < 0:
			second_from = now
			in_second = 0
			return
		in_second += 1
		if now - second_from >= 1000:
			pictures_ += in_second
			shown_ms += now - second_from
			slowest = minf(slowest, in_second * 1000.0 / (now - second_from))
			second_from = now
			in_second = 0
		return
	second_from = -1
	# one step without a fight is enough: "Fight again" has only a few of them, waiting for more counts two matches as
	# one
	if fight or shown_ms == 0:
		return
	match_number += 1
	var own: PackedInt64Array = game.program_memory() if game.has_method("program_memory") else PackedInt64Array([0, 0])
	say(("live scene: match %d over: program %d MB (most so far %d), graphics %d MB, Godot's own memory %d MB; "
			+ "the PC has %d MB free; %.1f pictures a second, %.1f in the slowest second, "
			+ "%d s counted") % [match_number, own[0] / 1e6, own[1] / 1e6,
			Performance.get_monitor(Performance.RENDER_VIDEO_MEM_USED) / 1e6,
			Performance.get_monitor(Performance.MEMORY_STATIC) / 1e6, OS.get_memory_info()["free"] / 1e6,
			pictures_ * 1000.0 / shown_ms, slowest, shown_ms / 1000])
	pictures_ = 0
	shown_ms = 0
	slowest = INF

var cut := PackedByteArray()   # the first block after a cut, while it waits for its picture
var cut_wait := 0

## The block is one or two steps ahead of the picture whose bars are up. In a fight that keeps the answer to a button
## short, but at a cut to another view the old bars would lie over the new scene, and a black or white cover would come
## after it: there the old view stays until the game shows the picture of that step.
func in_time(newer: PackedByteArray) -> PackedByteArray:
	if not cut.is_empty() and newer.size() >= 1024 and not same_fight(cut, newer):
		cut = PackedByteArray()   # the fight ended while the cut waited: its view must not come back
		return newer
	if cut.is_empty():
		if not showing or block.size() < 1024 or newer.size() < 1024 or not same_fight(block, newer) \
				or not is_cut(block, newer):
			return newer
		cut = newer
		cut_wait = 0
	cut_wait += 1
	var shown: int = game.bridge_stats().get("flip", 0)
	if shown != 0 and shown <= cut.decode_u32(12) and cut_wait <= 4 and newer.size() >= 1024:
		return block
	var first := cut
	cut = PackedByteArray()
	return first if newer.size() >= 1024 else newer

## both blocks are of a running fight on the same stage
func same_fight(a: PackedByteArray, b: PackedByteArray) -> bool:
	return a.decode_s32(16) != 0 and b.decode_s32(16) != 0 and a.decode_s32(20) == b.decode_s32(20)

## A jump of the camera: more than 25 degrees or 3 metres in one step, and far more than in the step before, or a fast
## flight would count as one cut after the other.
var cam_turn := 0.0
var cam_way := 0.0

func is_cut(a: PackedByteArray, b: PackedByteArray) -> bool:
	var steps := b.decode_u32(12) - a.decode_u32(12)
	if steps == 0:
		return false
	var ahead := []
	var eye := []
	for m: PackedByteArray in [a, b]:
		var v := m.slice(48, 112).to_float32_array()
		ahead.append(Vector3(v[2], v[6], v[10]))
		eye.append(Vector3(v[0], v[4], v[8]) * v[12] + Vector3(v[1], v[5], v[9]) * v[13]
				+ Vector3(v[2], v[6], v[10]) * v[14])
	var turn: float = ahead[0].angle_to(ahead[1]) / maxi(steps, 1)
	var way: float = eye[0].distance_to(eye[1]) / maxi(steps, 1)
	var jump := (turn > 0.44 and turn > 4.0 * cam_turn) or (way > 3.0 and way > 4.0 * cam_way)
	cam_turn = 0.0 if jump else turn
	cam_way = 0.0 if jump else way
	return jump

# Everything is made ready while the game shows its loading screen: the live block names the coming stage and the
# characters, and the game is asked to keep that screen up until all of it is in. A fight that was not announced is made
# ready under the game's own picture, as it runs.
var can_hold := false   # the game library knows hold_loading()
var known_until := 0   # a fight counts as announced for 20 s after its loading screen, and then as long as it goes on
var looked_at := 0   # when a block was looked at last
var coming := -1   # the stage the loading screen up now is for, -1 = none
var holding := false
var held_from := 0
var all_ready := false
var tail := ""

func hold(on: bool) -> void:
	if on == holding:
		return
	holding = on
	game.hold_loading(on)
	if on:
		held_from = Time.get_ticks_msec()
	else:
		say("live scene: the loading screen may end, %d ms after it was announced"
				% (Time.get_ticks_msec() - held_from))

const UNIT := [0, 2, 1, 3, 4, 5]   # the setup's places to the numbers the fighters get in the fight

## who is in the fight, or will be: [[key in crew, character, set of colours], ...]
func who(fight: bool) -> Array:
	var r := []
	if fight:
		for i in block.decode_s32(24):
			r.append(["%d:%03d" % [block.decode_s32(112 + 96 * i), block.decode_s32(120 + 96 * i)],
					"%03d" % block.decode_s32(120 + 96 * i), block.decode_u32(196 + 96 * i) >> 16 & 255])
	else:
		for i in 6:
			if block[1000 + i] != 255:
				r.append(["%d:%03d" % [UNIT[i], block[1000 + i]], "%03d" % block[1000 + i],
						block[1008 + i] if i < 4 else 0])
	# a second form with a model of its own and the model of the Ultimate Attack are loaded too: they come in the middle
	# of the match
	for m in r.duplicate():
		if int(m[0].get_slice(":", 0)) < 4:
			for more in more_models(m[1]):
				r.append([m[0] + more, m[1] + more, m[2]])
	return r

var others := {}   # character -> the endings of its other models; who() is asked for every picture, the disk only once

func more_models(chr: String) -> Array:
	if not others.has(chr):
		others[chr] = ["_1", "_ult"].filter(func(x): return FileAccess.file_exists("res://names/%s.json" % (chr + x)))
	return others[chr]

## those who have no model yet; a model made for another place, or left over from the fight before, is taken first
func missing(men: Array) -> Array:
	var r := men.filter(func(m): return not live.crew.has(m[0]))
	for m in r.duplicate():
		for k in live.crew.keys():
			if k.get_slice(":", 1) == m[1] and not men.any(func(x): return x[0] == k):
				live.crew[m[0]] = live.crew[k]
				live.crew.erase(k)
				r.erase(m)
				break
	return r

static func stage_at(n: int) -> String:
	return "res://stage%02d%s" % [n % SMALL, "p" if n >= SMALL else ""]

var told := -1   # the stage whose missing smaller form is in the log already

## the number of the stage to show: + SMALL when the game itself uses the smaller one and it is converted
func with_size(n: int) -> int:
	if n < 0 or block.decode_u32(1020) != 1:
		return n
	if live_stage == n + SMALL or FileAccess.file_exists(stage_at(n + SMALL) + "/scene.json"):
		return n + SMALL
	if told != n:
		told = n
		say("live scene: the smaller stage %d of 2 Players is not converted, the full one is shown" % n)
	return n

func get_ready(n: int, fight: bool) -> void:
	tail = " You can play on in the game's own picture." if fight else ""
	var men := who(fight)
	var new_ones := missing(men) if live and steps_done and not showing else []
	if fight and live_stage == n and new_ones.size() < men.size():
		# somebody joined the match while the game's own picture was up: only he is loaded, the rest is ready
		for m in new_ones:
			if live.read_man(m[1]):
				live.crew[m[0]] = live.make_man(m[1])
				if not live.crew[m[0]].is_empty():
					live.crew[m[0]].spot.visible = false
				break
		new_ones = []
	if live_stage != n or not new_ones.is_empty():
		all_ready = false
		if not FileAccess.file_exists(stage_at(n) + "/scene.json"):
			build(n)
		elif not first_shaders(n, men):
			# every shader text by itself first, so the game goes on in between; then the stage is quick
			return
		elif live_stage != n:
			build(n)
		else:
			again()
	if live and not steps_done:
		# the loading was left and somebody else is announced now, or a Support came: he needs his model too
		if late and men.any(func(m): return not live.crew.has(m[0])):
			count_again()
		prepare(men, fight)
	all_ready = live == null or steps_done

## back to the loading of the fighters, with every part and picture as it was before the count
func count_again() -> void:
	for s in steps.slice(step):
		for p in ([s] if s.size() and s[0] is Node else s):
			if is_instance_valid(p[0]):
				p[0].layers = p[1]
	live.stop_trying()
	end_try()   # the split view stays, its sheets of water stand in the stage
	say("live scene: other fighters than at the start of the loading, once more")
	again()

## the same stage again, with somebody who has no model yet
func again() -> void:
	prep_from = Time.get_ticks_msec()
	leave_marks()
	steps = []
	step = 0
	late = false
	cleared = false
	longest = 0
	fx_from = 0
	steps_done = false

# The first time, Godot has to build the shaders of a stage and its fighters. All at once that stopped the game for up
# to 100 s, so the scene is let into the picture in small steps, one node with new shaders at a time, under the game's
# own picture, with the count on screen.
# [node, layers] for each node with new shaders; the last entry is a list of such pairs, for all others
var steps := []
var steps_done := true
var step := 0
var step_at := 0
var prep_from := 0
var longest := 0
var late := false   # the fighters are in
var cleared := false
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
		# readable in a big window too
		note.add_theme_font_size_override("font_size", maxi(20, int(get_viewport().get_visible_rect().size.y / 36)))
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

var turn := 0   # steps of 45 degrees the camera still has to look around

## everybody at the first start place and the camera behind them, every part shown: what is drawn once here is not built
## in the fight
func line_up(men: Array) -> void:
	var at: Array = JSON.parse_string(FileAccess.get_file_as_string(stage_at(live_stage)
			+ "/scene.json")).starts.start
	var a := Vector3(at[0][0], at[0][1], at[0][2])
	var way := (Vector3(at[1][0], at[1][1], at[1][2]) - a).normalized()
	for i in men.size():
		var m: Dictionary = live.crew[men[i][0]]
		if m.is_empty():
			continue
		preload("res://colours.gd").dress(m, men[i][2], live.tex)
		m.spot.visible = true
		m.spot.position = a + way.cross(Vector3.UP) * (i - (men.size() - 1) / 2.0)
		for x in m.meshes:
			x[0].visible = true
		m.erase("bits")   # or a fighter kept from the match before, with the same parts hidden, would keep all of them
		# the first motion of a model makes ready all of its motions: about a quarter of a second
		var moves: PackedStringArray = m.ap.get_animation_list()
		if not moves.is_empty():
			m.ap.play(moves[0], 0.0)
			m.ap.seek(0.1, true)
	live.camera.look_at_from_position(a - way * 4.0 + Vector3(0, 2.2, 0), a + Vector3(0, 1, 0))
	turn = 8

## a few steps a pass: the missing fighters, the effect files, then everything into the picture bit by bit
func prepare(men: Array, fight: bool) -> void:
	if not late:
		if not fight and not cleared:   # the models of the match before make room first
			cleared = true
			missing(men)   # whoever is in both matches changes his place first
			live.let_go(men.map(func(m): return m[0]), men.map(func(m): return m[1]))
			preload("res://play.gd").keep_only(men.map(func(m): return live.model_of(m[1])))
		var left := missing(men)
		if not left.is_empty():   # one fighter a pass, Supports too although they are not called yet
			# several files are read at the same time, on threads; whose is there first comes first
			var there := left.filter(func(m): return live.read_man(m[1]))
			if there.is_empty():
				message("Godot is loading the fighters (%d of %d).%s"
						% [men.size() - left.size() + 1, men.size(), tail])
				return
			left = there + left.filter(func(m): return not there.has(m))
			var t := Time.get_ticks_msec()
			live.crew[left[0][0]] = live.make_man(left[0][1])
			if not live.crew[left[0][0]].is_empty():
				live.crew[left[0][0]].spot.visible = false
			say("live scene: fighter %s in %d ms" % [left[0][0], Time.get_ticks_msec() - t])
			message("Godot is loading the fighters (%d of %d).%s" % [men.size() - left.size() + 1, men.size(), tail])
			return
		var numbers := []
		for m in men:
			if not numbers.has(m[1].left(3)):
				numbers.append(m[1].left(3))
		if fight:   # a running fight does not wait for the effect files: a background thread reads them
			live._make_fx()
			for k in ["shared"] + numbers:
				live.fx.warm(k)
		else:
			if fx_from == 0:
				fx_from = Time.get_ticks_msec()
			if not live.load_effects(numbers):
				return
			say("live scene: effect files of %d characters in %d ms"
					% [numbers.size(), Time.get_ticks_msec() - fx_from])
			fx_from = 0
		late = true
		var t1 := Time.get_ticks_msec()
		if fight:
			live.show_block(block)
		else:
			line_up(men)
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
		say("live scene: %d shaders in %d steps, prepared after %d ms"
				% [seen.size(), steps.size(), Time.get_ticks_msec() - prep_from])
		step_at = Time.get_ticks_msec()
		built_at = step_at
		return
	if fight:   # it began while the effects were being tried: nobody keeps the grey shape
		live.stop_trying()
		leave_marks()
	# Godot's worker threads build in the background now; drawing at once would wait for all of them
	if get_viewport().disable_3d and marks.is_empty():
		var n := pipelines()
		if n != built:
			built = n
			built_at = Time.get_ticks_msec()
			message("Godot is preparing this stage (%d parts ready).%s" % [n, tail])
		if Time.get_ticks_msec() - built_at < 1000 and Time.get_ticks_msec() - step_at < 90000:
			return
		say("live scene: background work quiet after %d ms, %d pipelines" % [Time.get_ticks_msec() - step_at, n])
		draw_scene(true)   # under the game's picture from here on
		step_at = Time.get_ticks_msec()
		return
	var took := Time.get_ticks_msec() - step_at
	longest = maxi(longest, took)
	if not fight and still_building():   # the next drawing would stand still until all of it is done
		step_at = Time.get_ticks_msec()
		return
	if took > 200:
		say("live scene: step %d took %d ms, %d pipelines" % [step, took, pipelines()])
	step_at = Time.get_ticks_msec()
	# one look around, so that every part of the stage has been drawn once
	if step >= steps.size() and turn > 0 and not fight:
		turn -= 1
		live.camera.rotate_y(TAU / 8)
		return
	if step >= steps.size():
		if not fight:   # last, every effect picture, the zoom blur and the backdrop of the scenes once
			if fx_from == 0:
				fx_from = Time.get_ticks_msec()
			if trying_split == 0 and not live.try_effects():
				return
			if split_too and block.decode_u32(1020) == 1 and not try_split():
				return
			say("live scene: effects tried in %d ms" % (Time.get_ticks_msec() - fx_from))
			fx_from = 0
		steps_done = true
		if live.picture and not showing:
			live.picture.turn(false)
		if not fight:
			for m in men:
				if not live.crew[m[0]].is_empty():
					live.crew[m[0]].spot.visible = false
		note.visible = false
		drop_shaders()
		say("live scene: ready after %d ms, longest step %d ms" % [Time.get_ticks_msec() - prep_from, longest])
		say("live scene: with this match: " + held())
		return
	for more in (4 if took < 30 else 1):
		if step < steps.size():
			for s in ([steps[step]] if steps[step].size() and steps[step][0] is Node else steps[step]):
				if is_instance_valid(s[0]):
					s[0].layers = s[1]
			step += 1
	message("Godot is preparing this stage: %d of %d.%s" % [step, steps.size(), tail])

var fx_from := 0
var built := 0
var built_at := 0

## what Godot has built for the drawing so far: when it stops growing, the background work is done
func pipelines() -> int:
	var n := 0
	for k in [RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_MESH,
			RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_SURFACE,
			RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_DRAW]:
		n += RenderingServer.get_rendering_info(k)
	return n

var marks := []   # two empty tasks behind the building work, one for each queue of the worker threads
var marks_at := 0

var left_out := ""   # the stage whose HD pictures the game's own renderer leaves out
var left_until := 0   # about a second lies between the loading screen and the fight: the game draws its stage in it

## The HD pictures of a stage are in memory once: the game's renderer has the usual ones while the scene shows.
func leave_out(now: int, shown: bool) -> void:
	if coming >= 0:
		left_until = now + 5000
	shown = shown or now < left_until
	var at := stage_at(with_size(coming)) if coming >= 0 else left_out
	shown = shown and want_live and FileAccess.file_exists(at + "/scene.json")
	var newer := shown and at != left_out
	if newer:
		left_out = at
	game.scene_shows_stage(shown, ProjectSettings.globalize_path(at + "/textures") if newer else "")

## The loading was left before they were reached: the end of the program waits for them, without that it would crash.
func leave_marks() -> void:
	jobs.append_array(marks)
	marks = []

## The scene in the window or, with the Remaster look, in a picture of its own.
func draw_scene(on: bool) -> void:
	get_viewport().disable_3d = not on
	if live.picture:
		live.picture.turn(on)

## The first drawn part makes Godot queue the building work for every part of the scene. While that runs nothing of the
## scene is drawn, so the window goes on.
func still_building() -> bool:
	if marks.is_empty():
		var n := pipelines()
		if n == built:
			return false
		built = n
		marks_at = Time.get_ticks_msec()
		marks = [WorkerThreadPool.add_task(func(): pass, true), WorkerThreadPool.add_task(func(): pass, false)]
		draw_scene(false)
	if not marks.all(func(k): return WorkerThreadPool.is_task_completed(k)):
		message("Godot is building the shaders of this stage: %d s.%s"
				% [(Time.get_ticks_msec() - marks_at) / 1000, tail])
		return true
	for k in marks:
		WorkerThreadPool.wait_for_task_completion(k)
	marks = []
	draw_scene(true)
	if Time.get_ticks_msec() - marks_at > 200:
		say("live scene: %d pipelines built beside the loading screen in %d ms"
				% [built, Time.get_ticks_msec() - marks_at])
	return true

## what is held in memory when a match is prepared: for the log, to see whether something grows from match to match
func held() -> String:
	var root := get_tree().root
	return ("textures %d MB, shapes %d MB, all graphics %d MB, Godot's own memory %d MB, %d nodes, %d loose; "
			+ "kept: %d models, %d effect pictures, %d shaders and %d made from them") % [
			Performance.get_monitor(Performance.RENDER_TEXTURE_MEM_USED) / 1e6,
			Performance.get_monitor(Performance.RENDER_BUFFER_MEM_USED) / 1e6,
			Performance.get_monitor(Performance.RENDER_VIDEO_MEM_USED) / 1e6,
			Performance.get_monitor(Performance.MEMORY_STATIC) / 1e6,
			Performance.get_monitor(Performance.OBJECT_NODE_COUNT),
			Performance.get_monitor(Performance.OBJECT_ORPHAN_NODE_COUNT),
			preload("res://play.gd").kept_models.size(), preload("res://effect.gd").loaded().size(),
			root.get_meta("shaders").size() if root.has_meta("shaders") else 0,
			live.shared_shaders.size() if live != null else 0]

# The shaders on the window (shader_file() in stage_view.gd), and those the scene made from them (mesh_rules() in
# live_play.gd), that no material has worn for more than so many matches go; SHADERS_KEEP=-1 keeps them all.
var idle := {}   # name of a shader -> matches in a row that nobody wore it
var idle_made := {}   # the same for the scene's own; they go with the stage

func drop_shaders() -> void:
	var most := int(OS.get_environment("SHADERS_KEEP")) if OS.get_environment("SHADERS_KEEP") != "" else 1
	if most < 0:
		return
	drop_idle(get_tree().root.get_meta("shaders", {}), idle, most)
	drop_idle(live.shared_shaders, idle_made, most)

func drop_idle(kept: Dictionary, unworn: Dictionary, most: int) -> void:
	for n in kept.keys():
		var its: Shader = kept[n]
		if its != null and its.get_reference_count() > 2:   # this variable and the list; more = a material has it
			unworn.erase(n)
			continue
		unworn[n] = unworn.get(n, 0) + 1
		if unworn[n] > most:
			kept.erase(n)
			unworn.erase(n)

func build(n: int) -> void:
	live_stage = n
	leave_marks()
	idle_made.clear()
	prep_from = Time.get_ticks_msec()
	say("live scene: before this match: " + held())
	steps = []
	step = 0
	late = false
	cleared = false
	longest = 0
	fx_from = 0
	steps_done = false
	exposed = false
	trying_split = 0   # a try the last scene did not finish
	if split != null:
		split.queue_free()
		split = null
	if live:
		live.queue_free()
		live = null
	if not FileAccess.file_exists(stage_at(n) + "/scene.json"):
		say("live scene: stage %d is not converted, the game's own picture stays" % n)
		if note:
			note.visible = false
		return
	OS.set_environment("STAGE", stage_at(n))
	var t0 := Time.get_ticks_msec()
	live = load("res://live_play.tscn").instantiate()
	live.source = newest
	live.remaster_env = cfg.get("env", {})
	add_child(live)
	move_child(live, 0)
	say("live scene: %s built in %d ms" % [stage_at(n).get_file(), Time.get_ticks_msec() - t0])
	showing = true
	show_live(false)

func show_live(on: bool) -> void:
	if on == showing:
		return
	showing = on
	view.visible = rd or not on
	if on and live and live.picture and live.zoom:
		live.zoom.visible = live.zoom.pane.visible
	if not on and live and live.zoom:
		live.zoom.visible = false   # else the blur of the last moment stays over the results and the menus
	if live:
		live.show_glow(on)   # the same for the glow
	get_viewport().disable_3d = not on
	if live:
		live.process_mode = Node.PROCESS_MODE_INHERIT if on else Node.PROCESS_MODE_DISABLED
		# the light picture is not drawn either while the game's picture is up
		for v in live.find_children("*", "SubViewport", true, false):
			v.render_target_update_mode = SubViewport.UPDATE_ALWAYS if on else SubViewport.UPDATE_DISABLED

## in place of the window's own 3D picture; what lies over that one (glow, blur, rays) is made for a single camera
func make_split() -> void:
	if split != null and split.live == live:
		return
	if split != null:   # it belongs to the scene of another stage
		split.queue_free()
	split = SplitView.new()
	split.live = live
	split.after = draw_halves
	split.process_priority = 100   # after the scene has moved to the new step
	add_child(split)
	move_child(split, view.get_index())   # under the game's bars and texts

## behind the game's picture, before the match: both halves with their effects, glow and blur once, so that nothing is
## built when they first come. True = done
var trying_split := 0

func try_split() -> bool:
	trying_split += 1
	if trying_split == 1:
		make_split()
		split.try_out(live.camera)
		live.fx.set_cameras(split.cameras)
		for c in split.cameras:   # kept from the match before: this one has other pictures
			live.fx.try_out(live.fx.passes[c.get_instance_id()])
	if trying_split < 4 or trying_split < 60 and split.cameras.any(func(c):
			return not live.fx.passes[c.get_instance_id()].trial.is_empty()):
		return false
	if trying_split >= 60:
		say("live scene: the halves of the split screen were not drawn ahead")
	end_try()
	return true

## the try is over, or the loading was left before it was
func end_try() -> void:
	trying_split = 0
	if split == null or split.live != live:
		return
	for c in split.cameras:
		if live.fx.passes.has(c.get_instance_id()):
			live.fx.passes[c.get_instance_id()].trial = []
	split.turn(false)
	live.fx.set_cameras([live.camera])

func show_split(on: bool) -> void:
	if trying_split > 0:
		if coming >= 0 and want_live:
			return   # both halves are being drawn ahead, behind the loading picture
		end_try()
	split_due = on
	if on:
		make_split()
	elif split != null and split.live != live:
		split.queue_free()
		split = null
	if split == null:
		return
	var fx: Node3D = live.fx if live else null
	var fresh := on != split.visible
	if fresh:
		split.turn(on)
		if live:
			live.show_glow(showing and not on)
		if fx:
			fx.set_cameras(split.cameras if on else [live.camera])
			split_step = -1
			if live.detail != null:
				live.detail.other = split.cameras[1] if on else null
			if not on and showing:   # the scene draws them itself, but only with its next step
				fx.draw(live.camera)
	if on or fresh:   # only then: the preparing of the next match switches it itself
		get_viewport().disable_3d = on or not showing

## called after the scene has taken the new step: only then fighters, effects and both cameras are of the same one
func draw_halves() -> void:
	if not split_due or live == null or split.live != live:
		return
	split_due = false
	if view.texture:
		split.shape = view.texture.get_size()
	split.show_views(block, live.camera)
	if live.fx and split_step != live.last_frame:
		split_step = live.last_frame
		live.fx.draw(split.cameras[0])
		live.fx.draw(split.cameras[1], true)
	if live.zoom:   # that of the whole picture
		live.zoom.visible = false

## a player who has put a button of the game on F10 keeps it there
func f10_is_bound() -> bool:
	for k: String in cfg.get("env", {}):
		if (k.begins_with("PAD_KEY_") or k.begins_with("KB_KEY_")) and cfg.env[k].strip_edges().to_lower() in ["0x79",
				"121"]:
			return true
	return false

func _input(event: InputEvent) -> void:
	if event is InputEventKey and event.keycode == KEY_F10 and not f10_is_bound():
		if event.pressed and not event.echo:
			want_live = not want_live
		return
	super(event)

var square := QuadMesh.new()
var wearers: Node3D
var many := 1   # shaders a pass: more while they come out of the store, one while they are built
var by_text := RegEx.create_from_string("^[0-9a-f]{12}")

## stage_view.gd keeps every shader under its file's name on the window (shader_file() there): what is put there first
## is only taken later
func first_shader(path: String) -> void:
	var root := get_tree().root
	if not root.has_meta("shaders"):
		root.set_meta("shaders", {})
	var kept: Dictionary = root.get_meta("shaders")
	var n := path.get_file() if by_text.search(path.get_file()) else path
	if not kept.has(n):
		var its: Shader = load(path.simplify_path())
		if its == null:   # the log has Godot's own line about it; the stage tries it again
			say("live scene: shader file not loaded: " + path)
			return
		kept[n] = its
	# Godot only builds a shader when something wears it: a small square does, out of sight
	var m := ShaderMaterial.new()
	m.shader = kept[n]
	var one := MeshInstance3D.new()
	one.mesh = square
	one.material_override = m
	wearers.add_child(one)

var texts := []   # files still to do for the stage and the fighters of this fight
var texts_for := -1
var texts_all := 0
var texts_all_of := {}   # every file of the list, done or not
var texts_men := []   # whom the list was made for
var texts_from := 0

## Hands Godot the shader texts of the stage and of the fighters, some milliseconds a pass. true = all are in.
func first_shaders(n: int, men: Array) -> bool:
	var whose := men.map(func(m): return m[1])
	if texts_for == n and whose != texts_men:   # somebody else than when this list was made
		texts_men = whose
		for m in men:
			for f in fighter_texts(m[1]):
				if not texts_all_of.has(f):
					texts_all_of[f] = true
					texts.append(f)
					texts_all += 1
	if texts_for != n:
		texts_for = n
		texts_men = whose
		texts_from = Time.get_ticks_msec()
		text_at = texts_from
		many = 1
		longest_text = 0
		if is_instance_valid(wearers):
			wearers.queue_free()
		wearers = Node3D.new()
		add_child(wearers)
		texts = stage_texts(stage_at(n))
		for m in men:
			for f in fighter_texts(m[1]):
				if not texts.has(f):
					texts.append(f)
		texts_all = texts.size()
		texts_all_of.clear()
		for f in texts:
			texts_all_of[f] = true
		message("Godot is loading this stage." + tail)
		return false
	var now := Time.get_ticks_msec()
	var took := now - text_at   # the last pass with Godot's drawing in it: that is where the building happens
	text_at = now
	longest_text = maxi(longest_text, took)
	# behind a loading screen the picture may stand still for a moment, but not for seconds
	if tail == "":
		many = clampi(many * 2, 4, 12) if took < 700 else maxi(many / 2, 4)
	else:
		many = clampi(many * 2, 1, 16) if took < 60 else maxi(many / 2, 1)
	var last := texts.is_empty()   # the squares of the pass before have been in a drawing
	for k in many:
		if not texts.is_empty():
			first_shader(texts.pop_back())
	message("Godot is loading this stage: %d of %d.%s" % [texts_all - texts.size(), texts_all, tail])
	if not last:
		return false
	texts_for = -1
	wearers.queue_free()
	say("live scene: %d shader files, %d texts so far, in %d ms, longest %d ms"
			% [texts_all, get_tree().root.get_meta("shaders", {}).size(), Time.get_ticks_msec() - texts_from,
			longest_text])
	return true

var longest_text := 0
var text_at := 0

## the same choice as material_of() in stage_view.gd; a file it misses is only built later, with the stage
func stage_texts(at: String) -> Array:
	var out := []
	var scene = JSON.parse_string(FileAccess.get_file_as_string(at + "/scene.json"))
	if not scene is Dictionary:
		return out
	var names: Dictionary = scene.get("shader_files", {})
	for rec in scene["meshes"] + scene.get("far_meshes", []):
		var m = scene["materials"].get(rec.get("material")) if rec is Dictionary else null
		if m == null or m["shader"] == null:
			continue
		var sf: String = m["shader"]
		if rec.has("blend") and m.get("shader_blend") != null:
			sf = m["shader_blend"].replace("%s", str(rec["blend"]))
		elif rec.has("receiver") and not rec.has("blend") and m.get("shader_us") != null:
			sf = m["shader_us"]
		if int(rec.get("caster", 0)) == 2:
			sf = sf.replace(".gdshader", "_cast.gdshader")
		elif rec.has("two_sided"):
			sf = sf.replace(".gdshader", "_two.gdshader")
		var f: String = at + "/" + names.get(sf, [sf])[0]
		if not out.has(f) and FileAccess.file_exists(f):
			out.append(f)
	return out

## the shader files of one fighter or Support; num as the files in names, for example 003 or 003_1
func fighter_texts(num: String) -> Array:
	var out := []
	var n = JSON.parse_string(FileAccess.get_file_as_string("res://names/" + num + ".json")) \
			if FileAccess.file_exists("res://names/" + num + ".json") else null
	if n == null:
		return out
	var from: String = load("res://play.gd").FX + "fighters/" + n.model
	var info = JSON.parse_string(FileAccess.get_file_as_string(from + "/fighter.json"))
	if not info is Dictionary:
		return out
	for k in info["materials"]:
		var f: String = from + "/" + info["materials"][k]["shader"]
		if not out.has(f):
			out.append(f)
	return out
