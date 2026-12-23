extends Node3D
## Plays one layer of a J-Stars effect (the .json from export_effects.py) for the live scene; driven by live_fx.gd. The effect's local +Z is the
## direction of the blow; the caller sets the node's scale (1 effect unit = 0.1 times that).
## Here only what belongs to a whole part: when new pictures come (30 steps a second), when old ones go, the part's strength and place. The movement of each
## picture is worked out on the graphics card (fx_eval.gd); a picture is 4 numbers here: number in its part, birth, life, running number.
## Blend byte: 0 / 2 normal, 1 added, 3 subtracted (dark twins of the bright parts).
const Eval := preload("res://fx_eval.gd"); const FOR_GOOD := 1e9; const HAIR := 0.0001      # lives and births are whole steps of 1/30 s: without it the rounding decides
class Part:      # one part of the layer while it runs
	var p: Dictionary; var order := 0; var next := 0.0; var made := 0; var pics := PackedFloat32Array(); var first_end := INF; var good := false; var stays := false; var until := 0.0
	var delay := 0.0; var every := 0.0; var every_more := 0.0; var late := 0.0; var at_once := 1; var most := 1; var life_a := 0.0; var life_b := 0.0; var endless := false; var whole := 0.0
	var life := 0.0; var part_in := 0.0; var part_out := 0.0; var level := false; var upright := false; var attach := 0; var point_a := 0; var point_b := 0; var bits := 0; var front := 0.0
	var tex: RID; var key := ""; var blend := 0; var to := 1; var flags := 0; var book := -1; var place := Vector3.ZERO; var moves := false; var still := false; var seed_ := 0
var layer: Dictionary; var point := Callable(); var owner_man := -1      # body points of the fighter the effect belongs to
var tint := Vector3.ONE; var ending := false; var ended := -1.0      # ending: the game lets it run out, no new pictures
var tex_dir: String; var time := 0.0; var parts: Array[Part] = []; var rng := RandomNumberGenerator.new(); var born := 0; var base := 0
var standing := false; var lean := Vector3.ZERO      # standing: +Z is up whatever the layer says (effects without a direction)
var own_here := Transform3D.IDENTITY; var level := Transform3D.IDENTITY; var unit := 1.0
static var book := PackedFloat32Array()      # the fixed numbers of every part met so far, for fx_eval.gd
var SKIP := OS.get_environment("SKIP_PARTS")      # for finding out which part makes a wrong picture: "skill_005_02 L8 p13,..."

func start(l: Dictionary, textures: String, rng_seed := 1) -> void:
	layer = l; tex_dir = textures; rng.seed = rng_seed; base = (rng_seed % 65536) * 64
	scale = Vector3.ONE * 0.1
	var order := 0
	for p in layer.parts:
		order += 1
		if int(p.kind) & 0x800: _light(p); continue
		if int(p.kind) & 0x1000 and int(p.get("to", 1)) & 2 == 0: continue   # not the zoom blur: the same part (exp_resident_01 layer 2) runs with it and without it
		if SKIP != "" and ("%s L%d p%d" % [effect_name, layer.number, order]) in SKIP.split(","): continue
		var e := Part.new(); e.p = p; e.order = order; e.delay = p.delay; e.next = p.delay; e.seed_ = base + order; e.every = p.every; e.every_more = p.get("every_more", 0.0); e.late = p.get("late", 0.0)
		e.most = maxi(int(p.count[1]), 1); e.at_once = maxi(int(p.count[0]), 1); e.life_a = p.lives[0]; e.life_b = p.lives[1]; e.stays = e.life_a + e.life_b <= 0.0; e.life = p.life
		e.part_in = p.get("part_in", 0.0); e.part_out = p.get("part_out", 0.0); e.whole = e.part_in + e.life + e.part_out; e.endless = int(layer.endless) != 0
		# new pictures: at_once at a time every so many seconds, at most "most" at once, for the part's life (0 = the layer's time, or for good). Those that stay until the
		# part ends come in bursts too, up to the most (Vegeta's charge: 5 rays a time, 15 at clock 10)
		e.until = e.delay + e.whole if e.life > 0.0 else INF if e.endless else maxf(layer.duration, 0.1); e.good = e.stays and e.life <= 0.0 and e.endless
		if e.every <= 0.0 or (e.stays and int(p.count[1]) <= int(p.count[0])): e.every = -1.0
		parts.append(e)

## the rest of a part, when its first picture comes
func _open(e: Part) -> void:
	var p := e.p; var tx: Dictionary = p.tracks.texture[0]; var frame := int(p.get("frame", 0)); var solid := int(p.get("shape", -1)) >= 0; var a: Array = p.get("attach", [0, 0, 0, 0]); var plane := int(p.get("plane", 1 if int(p.facing) == 1 else 0))
	# byte +0x06 of a part: 6 = the world's up (dust ring of map_00 layer 7: flat although the blow went down); 4 = up as seen from the effect's own direction; 1 = pointing backwards.
	# Layers with bit 1 of their byte +0x0B stand upright whatever way the blow goes (Goku's charge, the smoke round a landing)
	e.level = standing or int(layer.get("upright", 0)) != 0 or frame & 6 == 6; e.upright = standing or int(layer.get("upright", 0)) != 0 or frame & 4 != 0
	e.attach = int(a[0]); e.point_a = int(a[1]); e.point_b = int(a[2]); e.blend = int(p.blend) & 3; e.to = int(p.get("to", 1)); var anchor := int(p.get("anchor", 0)); var turned := int(tx.value[1]) & 0x10000 != 0; var twice := int(tx.value[1]) & 0x300 == 0x300
	# the game draws part by part: those marked 2 first (behind), those marked 1 last (white flash, rays), the others by the distance of their place, the far ones first
	# (Confirmed at Sasuke's explosion: the 12 smoke parts of environment_02 lie in that order without a miss)
	e.front = [0.0, -1e5, 1e5, 0.0][clampi(int(p.get("front", 0)), 0, 3)]
	if solid: e.key = shape(int(p.shape)); e.still = e.key == ""      # exp_resident_01 names a shape 1 that the game's files do not have under that name
	if e.still: return
	e.tex = (_dds("%s/%s_m%02d.dds" % [tex_dir, effect_name, int(p.shape)]) if solid else texture(int(tx.value[0]))).get_rid()
	var wide: bool = int(p.get("bb", 1)) == 1 and p.tracks.size[0].value[0] * p.unit[0] * layer.scale >= 15.0    # a tint over the whole picture: the floor does not cut it
	e.flags = (1 if twice else 0) | (2 if turned else 0) | (4 if wide or int(p.get("front", 0)) == 1 else 0) | (8 if solid else 0)
	e.bits = (1 if e.upright else 0) | (2 if frame == 1 and not e.upright else 0) | (4 if solid else 0) | (8 if int(p.get("bb", 1)) == 0 else 0) | (16 if plane == 1 else 0) | (32 if turned or anchor == 2 else 0) | (64 if twice else 0) | (128 if e.to & 0x10 else 0) | (256 if anchor == 2 else 0)      # 0x10: smoke and dust take the effect's colour (the stage's light)
	if not p.has("at"): p["at"] = book.size() / 4; book.append_array(p.entry)
	e.book = p["at"]; var k: Array = p.tracks.track1; var s = k[0].get("spread")
	e.moves = k.size() > 1 or (s != null and s != [0.0, 0.0, 0.0, 0.0]); e.place = _place(e, Vector3(k[0].value[0], k[0].value[1], k[0].value[2]))
func _place(e: Part, o: Vector3) -> Vector3: return (Eval.UP_FRAME * Vector3(-o.x, o.y, o.z) if e.upright else Vector3(-o.x, o.y, -o.z if e.bits & 2 else o.z)) * 0.1 * float(layer.scale)

func _emit(e: Part) -> void:
	var rounds := 0
	while not ending and time >= e.next and e.next <= e.until and rounds < 8:
		rounds += 1
		if e.book < 0 and not e.still: _open(e)
		for i in mini(e.at_once, e.most - e.pics.size() / 4):
			var birth := ceilf((e.next + rng.randf() * e.late) * 30.0 - 0.01) / 30.0      # +0x1C: comes up to so much later; its age counts from the picture (30 a second) it is born in
			var life := e.life_a + rng.randf() * e.life_b      # it fades in and out over lives[2] and lives[3]
			if life <= 0.0: life = maxf(e.whole - maxf(birth - e.delay, 0.0) if e.life > 0.0 else maxf(layer.duration, 0.1), 0.01)
			if e.good: life = FOR_GOOD
			e.made += 1
			if e.still: continue
			born += 1; e.pics.append_array([e.made - 1, birth, life, born]); e.first_end = minf(e.first_end, birth + life)
		e.next = INF if e.every < 0.0 else e.next + maxf(e.every + rng.randf() * e.every_more, 1.0 / 30.0)      # the game counts in 30 steps a second
func _clear(e: Part) -> void:
	var left := PackedFloat32Array(); e.first_end = INF; var all_out := ending and time - ended >= e.part_out
	for i in range(0, e.pics.size(), 4):
		if time - e.pics[i + 1] >= e.pics[i + 2] - HAIR or (all_out and e.pics[i + 2] == FOR_GOOD): continue
		left.append_array(e.pics.slice(i, i + 4)); e.first_end = minf(e.first_end, e.pics[i + 1] + e.pics[i + 2])
	e.pics = left

## Moves the effect on
func advance(dt: float) -> void:
	time += dt
	if ending and ended < 0.0: ended = time
	for e in parts:
		if not e.pics.is_empty() and (time >= e.first_end - 0.001 or (ending and e.good)): _clear(e)      # first out, then in: the number at once counts only those still there
		if time >= e.next: _emit(e)
	for l in lights: l[0].visible = time >= l[1] and time < l[2]
	own_here = global_transform; unit = own_here.basis.get_scale().x
	var ahead := own_here.basis.z * Vector3(1, 0, 1); ahead = ahead.normalized() if ahead.length() > 0.01 * unit else Vector3.BACK
	level = Transform3D(Basis(Vector3.UP.cross(ahead), Vector3.UP, ahead) * unit, own_here.origin)

## the running number of the first picture on show, -1 = none; and how far away the part is, for the order
func first(e: Part) -> int:
	for i in range(0, e.pics.size(), 4): if time >= e.pics[i + 1] - HAIR and time - e.pics[i + 1] < e.pics[i + 2] - HAIR: return i
	return -1
func far(e: Part, i: int, eye: Vector3) -> float:
	if e.moves: var o := Eval.track(e.p, "track1", e.seed_ * 65599 + int(e.pics[i]) + 1, time - e.pics[i + 1]); e.place = _place(e, Vector3(o.x, o.y, o.z))
	return snappedf(((level if e.level else own_here) * e.place - eye).length(), 0.001) + e.front
## what fx_eval.gd needs of a running part in this picture
func head(e: Part) -> PackedFloat32Array:
	var h := level if e.level else own_here; var b := h.basis; var o := h.origin; var w := Vector3.ZERO; var z := Vector3.ZERO
	# a part comes up over part_in seconds, stays for life and goes out over part_out; one without a life of its own goes out like that when the effect is ended
	var t := time - e.delay; var s := clampf(t / e.part_in, 0.0, 1.0) if e.part_in > 0.0 else 1.0
	if e.part_out > 0.0:
		if e.life > 0.0: s *= clampf((e.whole - t) / e.part_out, 0.0, 1.0)
		if ended >= 0.0: s *= clampf(1.0 - (time - ended) / e.part_out, 0.0, 1.0)
	if e.attach >= 2 and owner_man >= 0 and point.is_valid():      # tied to a body point, 3 = somewhere between two
		w = point.call(owner_man, e.point_a)
		if w == Vector3.INF: w = Vector3.ZERO
		else:
			var back := h.affine_inverse(); z = back * point.call(owner_man, e.point_b) if e.attach == 3 else Vector3.ZERO; w = back * w
	return PackedFloat32Array([b.x.x, b.y.x, b.z.x, o.x, b.x.y, b.y.y, b.z.y, o.y, b.x.z, b.y.z, b.z.z, o.z, time, s, e.book, e.bits, tint.x, tint.y, tint.z, unit, w.x, w.y, w.z, e.seed_, z.x, z.y, z.z, e.flags, lean.x, lean.y, lean.z, 0.0])

## once for each effect file, on the thread that reads it
static func ready(file: Dictionary) -> void:
	for l in file.layers: for p in l.parts: if int(p.kind) & 0x800 == 0: p["entry"] = Eval.entry(l, p)

func _light(p: Dictionary) -> void:
	# colour and strength: track 9; reach: track 8 (the factor 4 is by eye)
	var l := OmniLight3D.new(); var c = p.tracks.track9[0].value
	l.light_color = Color(c[0] / 255.0, c[1] / 255.0, c[2] / 255.0); l.light_energy = 8.0 * c[3] / 64.0
	l.omni_range = 4.0 * p.tracks.track8[0].value[0]
	add_child(l); lights.append([l, p.delay, p.delay + p.life])

var lights := []
var effect_name := ""          # for the 3D shapes: effects/<set>/<effect>_mNN.shape.json
static var _files := {}        # pictures and shapes stay loaded, every attack uses the same few
func texture(n: int) -> Texture2D:
	var short := tex_dir + str(n)
	if not _named.has(short): _named[short] = ("%s/ef_b_resident_share_tex%03d.dds" if FileAccess.file_exists("%s/ef_b_resident_share_tex%03d.dds" % [tex_dir, n]) else "%s/%03d.dds") % [tex_dir, n]
	return _dds(_named[short])
static var _named := {}
func _dds(path: String) -> Texture2D:
	if not _files.has(path): _files[path] = ImageTexture.create_from_image(picture(path))
	return _files[path]
static func picture(path: String) -> Image:
	var im := Image.new(); im.load_dds_from_buffer(FileAccess.get_file_as_bytes(path))
	if im.get_format() == Image.FORMAT_DXT1: im.decompress()   # Godot ignores DXT1's see-through dots (stones and scraps became black squares); unpacked they are kept
	return im
static func keep(path: String, im: Image) -> void:      # a picture that was read ahead
	if not _files.has(path): _files[path] = ImageTexture.create_from_image(im)
static var meshes := {}         # shape file -> its corners, 5 numbers each, three a triangle
func shape(n: int) -> String:
	var path := "%s/../%s_m%02d.shape.json" % [tex_dir, effect_name, n]
	if not meshes.has(path):
		if not FileAccess.file_exists(path): return ""
		meshes[path] = corners(path)
	return path
static func corners(path: String) -> PackedFloat32Array:
	var d: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(path)); var f := PackedFloat32Array()
	for x in d.triangles: for k in 3: var i := int(x[k]); f.append_array([d.positions[i][0], d.positions[i][1], d.positions[i][2], d.uvs[i][0], d.uvs[i][1]])
	return f
