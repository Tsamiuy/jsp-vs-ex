extends "res://play.gd"
## The running game's fight on our stage with our fighters: takes one block of live_link.h (1024 bytes) per picture.
## Blocks may also be 99328 bytes (live_link_copy_all): then the fighters take the game's finished bones: its own change between
## motions, moving cloth and faces are in them. NO_BONES=1 poses them from our motions as before.
## set `source` to a Callable that gives the newest block as a PackedByteArray (empty = nothing yet); show_block() poses the scene.
## Test without the game: BLOCKS=res://blocks.bin with FRAMES and OUT as in play.gd.
var source := Callable(); var crew := {}; var last_frame := -1; var camera: Camera3D; const BIG := 99328; const FULL := 105488; const MOST := 107616; var fx: Node3D; var zoom: CanvasLayer; var use_bones := OS.get_environment("NO_BONES") == ""

## Materials whose shader text is the same apart from the comments share one shader, so the graphics card builds it once.
## how = back: the stage's shaders are also turned to one side (CULL=off leaves both); "" = only sharing (fighters)
var shared_shaders := {}; var comment := RegEx.create_from_string("//[^\n]*")
func share(n: Node, how: String, done: Dictionary) -> void:
	if n is MeshInstance3D and n.mesh:
		for k in n.mesh.get_surface_count():
			var m: Material = n.get_active_material(k)
			while m is ShaderMaterial and not done.has(m):
				done[m] = true
				if m.shader:
					var code: String = comment.sub(m.shader.code, "", true)
					if how != "": code = code.replace("cull_disabled", "cull_" + how)
					if not shared_shaders.has(code): var sh := Shader.new(); sh.code = code; shared_shaders[code] = sh
					if m.shader != shared_shaders[code]: m.shader = shared_shaders[code]
				m = m.next_pass
	for c in n.get_children(): share(c, how, done)

## The stage's breakable pieces as the game has them now: number, hidden bits, name numbers (behind the effects in the block)
var piece_bits := PackedByteArray()
func _init() -> void: pieces = {}
func show_pieces(b: PackedByteArray) -> void:
	var n := clampi(b.decode_s32(FULL), 0, 512); var bits := b.slice(FULL + 16, FULL + 80)
	if n == 0 or bits == piece_bits: return
	for i in n:
		var gone := bits[i >> 3] >> (i & 7) & 1
		if piece_bits.is_empty() or gone != (piece_bits[i >> 3] >> (i & 7) & 1):
			for m in pieces.get(b.decode_u32(FULL + 80 + 4 * i), []): m.visible = gone == 0
	piece_bits = bits

func play_match(cam: Camera3D) -> void:
	var how := OS.get_environment("CULL"); var done := {}   # the game draws nearly every stage part from one side: a ceiling below the camera is not in the way
	var new_files := FileAccess.get_file_as_string(dir + "/scene.json").contains("\"shader_files\"")   # stages converted with shared shader files have one-sided shaders of their own, each text once
	if not new_files: share(self, "back" if how == "" else "" if how == "off" else how, done)
	print("stage: ", done.size(), " materials, ", shared_shaders.size(), " shaders")
	camera = cam; cam.keep_aspect = Camera3D.KEEP_WIDTH
	if OS.get_environment("LINEUP") != "": await lineup(OS.get_environment("LINEUP").split(",")); return
	if OS.get_environment("BLOCKS") == "":   # live: the brightness is a fixed number per stage (the PC port never hands the measured average back), so it is right from the first picture
		if OS.get_environment("AUTO_EXPOSURE") != "1":
			for m in game_mats: m.set_shader_parameter("exposure", auto_key / maxf(auto_offset, 0.0001)); m.set_shader_parameter("screen_mix", true)
			if bloom_mat != null: bloom_mat.set_shader_parameter("threshold", bloom_offset)
		return
	var all := FileAccess.get_file_as_bytes(OS.get_environment("BLOCKS")); var size := all.decode_u32(4) if all.decode_u32(4) in [BIG, FULL, MOST] else 1024; var out := OS.get_environment("OUT"); DirAccess.make_dir_recursive_absolute(out)
	for w in OS.get_environment("FRAMES").split(","):
		if "-" in w:                               # "a-b": all blocks from a on first, so the effects are as old as in the game
			for i in range(int(w.get_slice("-", 0)), int(w.get_slice("-", 1))): show_block(all.slice(i * size, i * size + size))
			w = w.get_slice("-", 1)
		var b := all.slice(int(w) * size, int(w) * size + size); show_block(b); await expose(game_mats)
		var c0 := Time.get_ticks_usec(); show_block(b); print("posing us ", Time.get_ticks_usec() - c0)
		for i in 6: await get_tree().process_frame
		await RenderingServer.frame_post_draw
		get_viewport().get_texture().get_image().save_png(out + "/%05d.png" % int(w))
		if fx != null and OS.get_environment("FX_LIST") != "": print("== picture ", w); fx.list(camera)
	for k in crew: if not crew[k].is_empty() and not crew[k].missing.is_empty(): print("motions not in the model file: ", k, crew[k].missing.keys())
	print("video memory MB ", snappedf(Performance.get_monitor(Performance.RENDER_VIDEO_MEM_USED) / 1048576.0, 0.1), " textures ", snappedf(Performance.get_monitor(Performance.RENDER_TEXTURE_MEM_USED) / 1048576.0, 0.1), " buffers ", snappedf(Performance.get_monitor(Performance.RENDER_BUFFER_MEM_USED) / 1048576.0, 0.1))
	get_tree().quit()

func _process(_dt: float) -> void:
	if camera == null or not source.is_valid(): return
	var b: PackedByteArray = source.call()
	if b.size() >= 1024 and b.decode_u32(12) != last_frame: show_block(b)
	super(_dt)

## true = a running fight was shown
func show_block(b: PackedByteArray) -> bool:
	if b.size() < 1024 or b.decode_u32(0) != 0x314B4C4A: return false
	last_frame = b.decode_u32(12)
	if b.decode_s32(16) == 0:
		for k in crew: if not crew[k].is_empty(): crew[k].spot.visible = false
		if zoom != null: zoom.set_blur(0.0, 0.0, 1.0)      # else the last smear stays over the results and the menus
		if fx != null: fx.show_effects(b, 0, 0, camera)
		return false
	var v := []; for i in 16: v.append(b.decode_float(48 + 4 * i))
	var right := Vector3(-v[0], v[4], v[8]); var up := Vector3(-v[1], v[5], v[9]); var ahead := Vector3(-v[2], v[6], v[10])
	camera.global_transform = Transform3D(Basis(right, up, -ahead), -(right * v[12] + up * v[13] + ahead * v[14])); camera.fov = b.decode_float(28)
	if zoom == null: zoom = preload("res://zoom_blur.gd").new(); add_child(zoom)
	zoom.set_blur(b.decode_float(884) if b.decode_float(892) > 0.0 else 0.0, b.decode_float(888), b.decode_float(892))      # at the end of a match the game puts its settings back: strength 1 over a way of 0 = no blur
	var seen := {}; var keys := []
	for i in b.decode_s32(24):
		var o := 112 + 96 * i; var unit := b.decode_s32(o); var chr := b.decode_s32(o + 8); var key := "%d:%03d" % [unit, chr]
		keys.append(key)
		if b.decode_u32(o + 36) == 0: continue
		var own := "%03d" % chr
		if b.decode_u32(o + 92) == 1 and b.decode_u32(o + 72) == second_bones(own): own += "_1"; key += "_1"; keys[i] = key      # the second form has a model of its own
		if not crew.has(key): crew[key] = make_man(own)
		var m: Dictionary = crew[key]; seen[key] = true
		if m.is_empty(): continue
		form = clampi(b.decode_u32(o + 88), 0, 7)
		var ghost := b.decode_u32(o + 84) & 8 != 0
		if ghost != m.get("ghost", false):
			m.ghost = ghost
			for x in m.meshes: x[0].material_override = ghost_mat() if ghost else null
		m.spot.visible = true; m.spot.position = Vector3(-b.decode_float(o + 40), b.decode_float(o + 44), b.decode_float(o + 48)); m.spot.rotation = Vector3(0, -b.decode_float(o + 56), 0)
		var num := b.decode_s32(o + 12); var n := b.decode_u32(o + 72) if use_bones and b.size() >= BIG else 0
		if n > 0 and n == m.map.size(): set_bones(m, b.slice(1024 + i * 12288, 1024 + i * 12288 + n * 48).to_float32_array())
		else: n = 0
		var a := motion_name(m, num, b.decode_s32(o + 16), b.decode_float(o + 28), unit >= 4) if num >= 0 else ""
		if a == "" or not m.ap.has_animation(a):   # an Ultimate gives no motion number: the bones are right all the same, the parts are the usual ones
			if num >= 0: m.missing[[num, a]] = true
			for x in m.meshes: x[0].visible = visible_part(m.parts, x[1], "", 0.0)
			continue
		var time := b.decode_float(o + 20)
		if m.ap.current_animation != a: m.ap.play(a, 0.0)
		if n > 0: m.ap.seek(minf(time / 30.0, m.ap.get_animation(a).length), true); set_bones(m, b.slice(1024 + i * 12288, 1024 + i * 12288 + n * 48).to_float32_array())
		else: m.ap.seek(minf(time / 30.0, m.ap.get_animation(a).length), true); m.sk.set_bone_pose_position(0, m.sk.get_bone_rest(0).origin)
		for x in m.meshes: x[0].visible = visible_part(m.parts, x[1], a, time)
	for k in crew: if not seen.has(k) and not crew[k].is_empty(): crew[k].spot.visible = false
	if b.size() >= MOST: show_pieces(b)
	if b.size() >= FULL and OS.get_environment("NO_FX") == "":
		if fx == null: fx = preload("res://live_fx.gd").new(); fx.dir = FX + "effects/"; fx.point = body_point; add_child(fx); fx.warm("shared")
		for i in b.decode_s32(24): fx.warm("%03d" % b.decode_s32(112 + 96 * i + 8))
		listed.clear()
		for i in b.decode_s32(24): listed.append(crew.get(keys[i] if i < keys.size() else "", {}))
		fx.show_effects(b, BIG + 16, clampi(b.decode_s32(BIG), 0, 64), camera)
	return true

## Where a body point of the effect files is (their own numbers); who = place in the block's list
const POINTS := ["NULL", "RESERVE", "WAIST", "SPINE1", "NECK", "HEAD", "SHOULDER_L", "SHOULDER_R", "ELBOW_L", "ELBOW_R", "WRIST_L", "WRIST_R", "EFFECT_L", "EFFECT_R", "THIGH_L", "THIGH_R", "CLANK_L", "CLANK_R", "TOE1_L", "TOE1_R"]
var listed := []
func body_point(who: int, n: int) -> Vector3:
	if who < 0 or who >= listed.size() or listed[who].is_empty(): return Vector3.INF
	var m: Dictionary = listed[who]; var k: int = m.sk.find_bone(POINTS[n]) if n < POINTS.size() else -1
	return m.sk.global_transform * m.sk.get_bone_global_pose(k).origin if k >= 0 else m.spot.global_position

## the game's matrices (its bone order, x the other way round) as poses of our skeleton: each bone relative to its parent
## The game's loose cloth leaves some matrices skewed (Seiya's hip guards: OPTION_41, 45, 47, 49), which a Skeleton3D pose cannot hold: it keeps
## turning, size and place only. So a child is worked out from what the skeleton really makes of its parent (else a nearly flat skewed parent
## blew the child up: the long blade beside Seiya on the results screen), and the skewed ones themselves are put right after the skeleton's own update.
func set_bones(m: Dictionary, f: PackedFloat32Array) -> void:
	var g: Array[Transform3D] = []; g.resize(m.map.size()); var skew := []
	for i: int in m.map.size():
		var k: int = i * 12
		var x := Vector3(f[k], -f[k + 1], -f[k + 2]); var y := Vector3(-f[k + 3], f[k + 4], f[k + 5]); var z := Vector3(-f[k + 6], f[k + 7], f[k + 8]); var t := Transform3D(x, y, z, Vector3(-f[k + 9], f[k + 10], f[k + 11]))
		if m.map[i] < 0: g[i] = t; continue
		if absf(x.dot(y)) + absf(x.dot(z)) + absf(y.dot(z)) > 0.01:
			skew.append([m.map[i], t]); var a := x.normalized(); var c := a.cross(y).normalized()
			if c.length() > 0.5: t.basis = Basis(a * x.length(), c.cross(a) * y.length(), c * z.length())
			else: t.basis = Basis.IDENTITY
		g[i] = t; m.sk.set_bone_pose(m.map[i], g[m.up[i]].affine_inverse() * t if m.up[i] >= 0 else t)
	m.skew = skew
	if not RenderingServer.frame_pre_draw.is_connected(put_skewed): RenderingServer.frame_pre_draw.connect(put_skewed)

func put_skewed() -> void:
	for k in crew:
		var m: Dictionary = crew[k]
		if m.is_empty() or not m.has("skew") or not m.spot.visible or m.skew.is_empty(): continue
		if not m.has("skins"):      # every skin of the fighter: its number on the graphics card, and bone -> its places in it
			m.skins = []; var known := {}
			for x in m.meshes:
				var r: SkinReference = x[0].get_skin_reference()
				if r == null or known.has(r.get_skeleton()): continue
				known[r.get_skeleton()] = true; var s: Skin = r.get_skin(); var at := {}
				for b in s.get_bind_count():
					var n: int = m.sk.find_bone(s.get_bind_name(b)) if s.get_bind_name(b) != &"" else s.get_bind_bone(b)
					if not at.has(n): at[n] = []
					at[n].append([b, s.get_bind_pose(b)])
				m.skins.append([r.get_skeleton(), at])
		for q in m.skins: for w in m.skew: for b in q[1].get(w[0], []): RenderingServer.skeleton_bone_set_transform(q[0], b[0], w[1] * b[1])

## a fighter too close to the camera: the game draws one flat grey shape (128 of 255, strength 128 of 255), every pixel once
var ghost_m: ShaderMaterial
## left out of the small light picture the glow is made from: 0.5 is a very bright light there and the whole screen turned white
func ghost_mat() -> ShaderMaterial:
	if ghost_m == null:
		ghost_m = ShaderMaterial.new(); ghost_m.shader = Shader.new()
		ghost_m.shader.code = "shader_type spatial;\nrender_mode unshaded, blend_mix, cull_back, depth_draw_never, shadows_disabled;\nstencil_mode read, write, compare_not_equal, 77;\nvoid fragment() { if ((CAMERA_VISIBLE_LAYERS & (1u << 19u)) == 0u) discard; ALBEDO = vec3(0.502); ALPHA = 0.502; }"
	return ghost_m

var second := {}      # how many bones the second form's own model has; 0 = there is none
func second_bones(num: String) -> int:
	if not second.has(num):
		var f := "res://names/%s_1.json" % num; second[num] = JSON.parse_string(FileAccess.get_file_as_string(f)).bones.size() if FileAccess.file_exists(f) else -1
	return second[num]

func make_man(num: String) -> Dictionary:
	var f := "res://names/" + num + ".json"
	if not FileAccess.file_exists(f): print("no model for character ", num); return {}
	var n: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(f)); var m := add_man(n.model)
	if m.is_empty(): return m
	var done := {}; if not DirAccess.dir_exists_absolute(FX + "fighters/_shaders"): share(m.spot, "", done)
	print(n.model, ": ", done.size(), " materials, shaders with the stage's now ", shared_shaders.size())
	m.packs = n.packs; m.map = PackedInt32Array(); m.up = PackedInt32Array()
	for b in n.bones: m.map.append(m.sk.find_bone(b))
	for i in m.map: m.up.append(m.map.find(m.sk.get_bone_parent(i)) if i >= 0 else -1)
	return m

## packs of a Support with the same number of motions are told apart by the motion's length
func motion_name(m: Dictionary, num: int, count: int, length: float, support: bool) -> String:
	var k := str(num); var maybe := ""
	for p in m.packs:
		if int(p.count) != count or p.support != support or not p.names.has(k): continue
		if absf(float(p.lengths.get(k, -9.0)) - length) < 0.6: return p.names[k]
		if maybe == "": maybe = p.names[k]
	return maybe

## LINEUP=028_gintoki,... AT="x,z,turn" (game axes): fighters side by side in the standing motion, one picture OUT/lineup.png
func lineup(models: PackedStringArray) -> void:
	var at := OS.get_environment("AT").split_floats(","); var turn := at[2]; var side := Vector3(cos(turn), 0, sin(turn)); var front := Vector3(-sin(turn), 0, cos(turn)); var mid := Vector3(-at[0], 0, at[1])
	for i in models.size():
		var m := add_man(models[i]); m.spot.position = mid + side * (i - (models.size() - 1) / 2.0) * 1.3; m.spot.rotation.y = -turn
		var a := ""
		for q in m.ap.get_animation_list(): if q.ends_with("00_00_stand"): a = q
		m.ap.play(a); m.ap.seek(0.4, true); m.sk.set_bone_pose_position(0, m.sk.get_bone_rest(0).origin)
		for x in m.meshes: x[0].visible = visible_part(m.parts, x[1], a, 12.0)
	camera.fov = 60.0; camera.look_at_from_position(mid + front * 4.2 + Vector3(0, 1.5, 0), mid + Vector3(0, 1.0, 0)); await expose(game_mats)
	for i in 6: await get_tree().process_frame
	await RenderingServer.frame_post_draw
	get_viewport().get_texture().get_image().save_png(OS.get_environment("OUT") + "/lineup.png"); get_tree().quit()
