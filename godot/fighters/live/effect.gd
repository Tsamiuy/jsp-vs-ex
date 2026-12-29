extends Node3D
## Plays one layer of a J-Stars effect (the .json from export_effects.py) for the live scene; driven by live_fx.gd. The
## effect's local +Z is the direction of the blow; the caller sets the node's scale (1 effect unit = 0.1 times that).
## Here only what belongs to a whole part: when new pictures come (30 steps a second), when old ones go, the part's
## strength and place. The movement of each picture is worked out on the graphics card (fx_eval.gd); a picture is 4
## numbers here: number in its part, birth, life, running number.
## Blend byte: 0 normal, 1 added, 2 a cut-out (a dot is there or not: stones, scraps), 3 subtracted (dark twins of the
## bright parts).
const HdPack := preload("res://hd_pack.gd")
const Eval := preload("res://fx_eval.gd")
const FOR_GOOD := 1e9
# lives and births are whole steps of 1/30 s: without it the rounding decides
const HAIR := 0.0001
const STEP := 1.0 / 30.0

class Part:   # one part of the layer while it runs
	var p: Dictionary
	var order := 0
	var next := 0.0
	var made := 0
	var pics := PackedFloat32Array()
	var turns := PackedInt32Array()   # the running number of each picture, for the order of the drawing
	var left := false   # its pictures stay in the world where each was born, the others go with the effect
	var places := PackedVector3Array()   # where that was, one for each picture
	# one that lies somewhere between two points (attach 3 and 5): how far along, and where that was in the world
	var shares := PackedFloat32Array()
	var betweens := PackedVector3Array()
	var first_end := INF
	var good := false
	var stop := INF
	var over := INF
	var own_out := 0.0
	var linger := 0.0   # how long it stays as it is after its layer has ended, without new pictures, before it goes out
	var stays := false
	var until := 0.0
	var delay := 0.0
	var every := 0.0
	var every_more := 0.0
	var wait := 0.0   # a new picture is shown so many seconds later, plus up to "late" by chance
	var late := 0.0
	var at_once := 1
	var most := 1
	var life_a := 0.0
	var life_b := 0.0
	var endless := false
	var whole := 0.0
	var life := 0.0
	var part_in := 0.0
	var part_out := 0.0
	var face := 0
	var attach := 0
	var point_a := 0
	var point_b := 0
	var bits := 0
	var bits_held := 0   # 131072: it began a step later than its file says (hold())
	var front := 0.0
	var tex: RID
	var film: Array[RID] = []   # the pictures a 3D shape shows in turn, and how many a second
	var film_speed := 0.0
	var key := ""
	var blend := 0
	var to := 1
	var flags := 0
	var book := -1
	var place := Vector3.ZERO
	var moves := false
	var still := false
	var seed_ := 0
	var ribbon := 0.0   # a ribbon: how long a point of it stays
	var trail: Array[Vector4] = []   # its points, the oldest first: place in the world and when it was put there
	var cell := -1   # the cell of its picture the game has drawn by chance, -1 = not told
	var kept := PackedVector3Array()   # the four places of _spot() when they were taken once, for good
	var frame := Transform3D()   # _frame() from the sorting, for the drawing of the same picture
	var framed := false
	# what the second camera of a split screen takes over from the first: the head, the first picture on show and the
	# place are the same for both, but for a part that faces the camera; each with the round (looks) it was made in
	var head := PackedFloat32Array()
	var headed := -1
	var begins := -1
	var begun := -1
	var placed := -1
	var way := Basis()   # and the way it points
	var way_kept := false
	var last := PackedVector3Array()   # the four places in the last step, where they are remembered

var layer: Dictionary
# point(owner_man, number) = where a body point of the fighter the effect belongs to is now, Vector3.INF = unknown
var point := Callable()
var point_way := Callable()   # (fighter, number of the point) -> which way it points, zero = not known
## how far its fighter goes in one of the game's steps (30 a second), in metres, turned by his turn (live_fx.gd)
var going := Vector3.ZERO
var owner_man := -1
var tint := Vector3.ONE
# ending: the game lets it run out, no new pictures
var ending := false
var ended := -1.0
var own_scale := 1.0   # the file's own scale, times the size the game gives in every step
var held := false   # it began while a hit held everything still
var lead := 0.0   # how far the offset and size of its parts run before the age of their pictures, in seconds
var tex_dir: String
var time := 0.0
var parts: Array[Part] = []
var rng := RandomNumberGenerator.new()
var born := 0
var base := 0
var second := Vector3.INF   # the effect's second place in the world (its shot now), INF = the same as its first
var own_here := Transform3D.IDENTITY
static var camera_at := Vector3.ZERO
static var looks := 0   # goes up with every picture, not with its second camera
var unit := 1.0
static var book := PackedFloat32Array()   # the fixed numbers of every part met so far, for fx_eval.gd
# for finding out which part makes a wrong picture: "skill_005_02 L8 p13,..."
var SKIP := OS.get_environment("SKIP_PARTS")

func start(l: Dictionary, textures: String, rng_seed := 1) -> void:
	layer = l
	tex_dir = textures
	rng.seed = rng_seed
	base = (rng_seed % 65536) * 64
	scale = Vector3.ONE * 0.1
	var order := 0
	for p in layer.parts:
		order += 1
		# not the zoom blur: the same part (exp_resident_01 layer 2) runs with it and without it
		if int(p.kind) & 0x1000 and int(p.get("to", 1)) & 2 == 0:
			continue
		if SKIP != "" and ("%s L%d p%d" % [effect_name, layer.number, order]) in SKIP.split(","):
			continue
		var e := Part.new()
		e.p = p
		e.order = order
		e.delay = Eval.begins(p)
		e.next = p.delay
		e.seed_ = base + order
		e.every = p.every
		e.every_more = p.get("every_more", 0.0)
		e.wait = p.get("wait", 0.0)
		e.late = p.get("late", 0.0)
		e.most = maxi(int(p.count[1]), 1)
		e.at_once = maxi(int(p.count[0]), 1)
		e.life_a = p.lives[0]
		e.life_b = p.lives[1]
		e.stays = e.life_a + e.life_b <= 0.0
		e.ribbon = Eval.ribbon(p)
		e.left = Eval.left_behind(p)
		e.life = p.life
		e.part_in = p.get("part_in", 0.0)
		e.part_out = p.get("part_out", 0.0)
		# one whose pictures live on after it (bit 0x80 of the part's first word) stays too, but its pictures go out at
		# once (Ace's ring of fire, skill_001_02 layer 8)
		e.linger = p.get("linger", 0.0) if int(p.kind) & 0x80 == 0 else 0.0
		e.whole = e.part_in + e.life + e.part_out
		# a layer without a length runs until the game ends it, like an endless one (burning_008 layer 0)
		e.endless = int(layer.endless) != 0 or layer.duration <= 0.0
		# new pictures: at_once at a time every so many seconds, at most "most" at once, for the part's life (0 = the
		# layer's time, or for good). Those that stay until the part ends come in bursts too, up to the most (Vegeta's
		# charge: 5 rays a time, 15 at clock 10)
		e.until = e.delay + e.whole if e.life > 0.0 else INF if e.endless else maxf(layer.duration, 0.1)
		var ends: bool = not e.endless and layer.duration > 0.0
		e.good = e.stays and e.life <= 0.0 and (e.endless or ends)
		# stop = its time ends: its own, or its layer's (then no new pictures). A part without a time of its own still
		# goes out over part_out. After that all its pictures vanish at once; with bit 0x80 of the part's first word
		# they live on instead, and those without a life of their own have only their own way out from "stop" on
		if e.life > 0.0:
			e.stop = e.delay + e.whole
		if ends:
			e.until = minf(e.until, maxf(layer.duration, 0.1))
			e.stop = minf(e.stop, maxf(layer.duration, 0.1) + e.linger)
		if _pictures_stay(p):
			# where coming and going count within a picture's life there is no way out left: they vanish with the part
			e.own_out = maxf(maxf(p.lives[3], p.get("shrink", 0.0)), 0.0) if int(p.facing) & 1 == 0 else 0.0
		else:
			e.over = e.delay + e.whole if e.life > 0.0 else e.stop + e.part_out
		# p.flags (byte +0x319 of the part): 2 and 4 make their pictures once; the others without a wait fill up again
		# in every step
		if int(p.flags) in [2, 4] or (e.every <= 0.0 and int(p.flags) not in [0, 5, 6, 7]) or (e.stays
				and int(p.count[1]) <= int(p.count[0])):
			e.every = -1.0
		if int(p.kind) & 0x800:
			_hang(e)
			lights.append(e)
		else:
			parts.append(e)

## bit 0x80 of a part's first word: its pictures live on after it. A light has none, it ends with its time
static func _pictures_stay(p: Dictionary) -> bool:
	return int(p.kind) & 0x880 == 0x80

## what a part hangs on
func _hang(e: Part) -> void:
	var p := e.p
	var a: Array = p.get("attach", [0, 0, 0, 0])
	# byte +0x06 of a part: which way it points. 0 ahead, 1 back, 2 and 3 to the sides, 4 up, 5 down, all as seen from
	# the effect's own direction; 6 up and 7 down in the world, whatever way the blow goes (dust ring of map_00
	# layer 7); 8 as a body point does; 9 at the camera
	e.face = clampi(int(p.get("frame", 0)), 0, 9)
	# the game's own switch: 0 where the effect is, 1 its second place (where its shot is now), 2 a body point,
	# 3 somewhere between two body points, 5 somewhere between its two places
	e.attach = int(a[0]) if int(a[0]) in [1, 2, 3, 5] else 0
	e.point_a = int(a[1])
	e.point_b = int(a[2])

## the rest of a part, when its first picture comes
func _open(e: Part) -> void:
	var p := e.p
	var tx: Dictionary = p.tracks.texture[0]
	var solid := int(p.get("shape", -1)) >= 0
	var plane := int(p.get("plane", 1 if int(p.facing) == 1 else 0))
	_hang(e)
	e.blend = int(p.blend) & 3
	e.to = int(p.get("to", 1))
	# how it lies (fx_eval.gd): with 1 or 3 the drawing turns it a quarter first; mode 2 = left and right by chance.
	# folds: the picture is a quarter of the whole, turned round the middle (0x300) or mirrored both ways (0x400)
	var turned := int(tx.value[1]) >> 16 in [1, 3] and int(tx.get("mode", 0)) & 2 == 0
	# a 3D shape is whole as it is
	var folds := 0 if solid else int(tx.value[1]) & 0x700
	var twice := folds == 0x300 or folds == 0x400
	# the game draws part by part: those marked 2 first (behind), those marked 1 last (white flash, rays), the others by
	# the distance of their place, the far ones first (checked at Sasuke's explosion: the 12 smoke parts of
	# environment_02 lie in that order without a miss)
	e.front = [0.0, -1e5, 1e5, 0.0][clampi(int(p.get("front", 0)), 0, 3)]
	# cut-outs (stones, scraps) come before all others: the game draws them into the 3D picture
	if e.blend == 2 and e.to & 0x21:
		e.front = 2e5
	# exp_resident_01 names a shape 1 that the game's files do not have under that name
	if solid:
		e.key = shape(int(p.shape))
		e.still = e.key == ""
	if e.still:
		return
	e.tex = (_dds("%s/%s_m%02d.dds" % [tex_dir, effect_name, int(p.shape)]) if solid
			else texture(int(tx.value[0]))).get_rid()
	if solid and p.has("film"):
		e.film_speed = p.film[1]
		for i in int(p.film[0]):
			e.film.append(_dds("%s/%s_m%02d_%02d.dds" % [tex_dir, effect_name, int(p.shape), i]).get_rid())
	e.flags = (1 if folds == 0x300 else 0x10 if folds == 0x400 else 0) | (2 if turned else 0) | (4
			if int(p.get("front", 0)) in [1, 2] else 0) | (8 if solid else 0)
	# - e.flags go to the drawing (fx_pass.gd): 1 turned quarters, 0x10 mirrored quarters, 2 a quarter turn, 4 over
	# everything (those drawn first and last: the game tests no depth for them, for all others it does), 8 a 3D shape.
	# - e.bits go to fx_eval.gd: 4 a 3D shape, 8 does not face the camera, 16 lies along its
	# direction, 64 is twice the size (a quarter of the whole), 128 takes the effect's colour (smoke and dust: the
	# stage's light), 512 keeps the size its part had when the picture was born, 32768 its offset, 8192 a
	# beam, 65536 a 3D shape as long as the way to the effect's second place; from 1024 on the way it points, 0 to 7
	# (8 and 9 come with _frame); 131072 began a step late, 262144 see lead.
	# - e.to says where it is drawn: 1, 4 or 8 colour, 0x20 also glow, 2 without 1, 4 and 8 bending; 0x10 is bit 128.
	e.bits = ((4 if solid else 0) | (8 if int(p.get("bb", 1)) == 0 else 0) | (16 if plane == 1 else 0)
			| (64 if twice else 0) | (128 if e.to & 0x10 else 0) | (512 if int(p.kind) & 0x20 else 0)
			| (1024 * e.face if e.face < 8 else 0) | (8192 if Eval.is_beam(p) else 0)
			| (32768 if int(p.kind) & 8 else 0) | (65536 if solid and int(p.get("stretch", 0)) == 1 else 0))
	e.bits |= e.bits_held
	e.book = p["at"]
	var k: Array = p.tracks.track1
	var s = k[0].get("spread")
	e.moves = k.size() > 1 or (s != null and s != [0.0, 0.0, 0.0, 0.0])
	e.place = _place(e, Vector3(k[0].value[0], k[0].value[1], k[0].value[2]))

## where the effect is (0), its second place (1) and the two body points of the part (2 and 3, INF = unknown)
func _spot(e: Part, which: int) -> Vector3:
	if not e.kept.is_empty():
		return e.kept[which]
	if which == 1 and second != Vector3.INF:
		return second
	if which >= 2:
		return point.call(owner_man, e.point_a if which == 2 else e.point_b) if owner_man >= 0 and point.is_valid() \
				else Vector3.INF
	return own_here.origin

## bit 2 of a part's first word: its place is taken once, when it begins, and it does not go on with the fighter
## (Kenshin's signs and the swirl of his sword); bit 4: the same for the way it points
func _keep(e: Part) -> void:
	if int(e.p.kind) & 4:
		e.way = _frame(e).basis.orthonormalized()   # the size goes on changing
		e.way_kept = true
	if int(e.p.kind) & 2:
		e.kept = PackedVector3Array([_spot(e, 0), _spot(e, 1), _spot(e, 2), _spot(e, 3)])

## what a second figure's effect needs when the figure goes and another gets its model: the places of the last step
func remember() -> void:
	for e: Part in parts + lights:
		e.last = PackedVector3Array([_spot(e, 0), _spot(e, 1), _spot(e, 2), _spot(e, 3)])

func stand_still() -> void:
	for e: Part in parts + lights:
		if e.kept.is_empty() and not e.last.is_empty():
			e.kept = e.last

## where a part hangs: the effect's place, its second place or its (first) body point
func _hook(e: Part) -> Vector3:
	if e.attach == 1:
		return _spot(e, 1)
	if e.attach in [2, 3]:
		var at := _spot(e, 2)
		return at if at != Vector3.INF else _spot(e, 0)
	return _spot(e, 0)

## the other one of the two points it lies between
func _far_end(e: Part) -> Vector3:
	var at := _spot(e, 1 if e.attach == 5 else 3)
	return at if at != Vector3.INF and _spot(e, 2) != Vector3.INF or e.attach == 5 else _spot(e, 0)

func _place(e: Part, o: Vector3) -> Vector3:
	return Eval.FACES[e.face if e.face < 8 else 0] * Vector3(-o.x, o.y, o.z) * 0.1 * float(layer.scale)

func _emit(e: Part) -> void:
	var rounds := 0
	# what is due in the very step it is told to end still comes, as in the game (skill_033_00 layer 8 part 17: every
	# 9 steps, ended in the 9th)
	while (not ending or e.next <= ended + HAIR) and time >= e.next - HAIR and e.next <= e.until and rounds < 8:
		rounds += 1
		if e.book < 0 and not e.still:
			_open(e)
			_keep(e)
		for i in mini(e.at_once, e.most - e.pics.size() / 4):
			# late: comes up to so much later; its age counts from the picture (30 a second) it is born in
			var birth := ceilf((e.next + e.wait + rng.randf() * e.late) * 30.0 - 0.01) / 30.0
			var life := e.life_a + rng.randf() * e.life_b
			# most live longer by their coming (fading in, growing) and going (fading out, shrinking)
			if life > 0.0 and not Eval.own_length(e.p):
				life += maxf(maxf(e.p.lives[2], e.p.get("swell", 0.0)),
						0.0) + maxf(maxf(e.p.lives[3], e.p.get("shrink", 0.0)), 0.0)
			if life <= 0.0:
				life = maxf(e.whole + e.own_out - maxf(birth - e.delay, 0.0) if e.life > 0.0
						else maxf(layer.duration, 0.1), 0.01)
			if e.good:
				life = FOR_GOOD
			e.made += 1
			if e.still:
				continue
			born += 1
			# an offset or size of its own is that of the step before it was made, not of the later one it shows in
			# (a row of rings along a shot begins at the hand)
			var kept := birth
			if e.wait > 0.0 or e.late > 0.0:
				kept = (ceilf(e.next * 30.0 - 0.01) - ceilf(e.delay * 30.0 - 0.01) - 1.0) / 30.0 + e.delay
			e.pics.append_array([e.made - 1, birth, life, kept])
			e.turns.append(born)
			# the place of the step it is made in, also when it shows only later
			if e.left:
				e.places.append(_hook(e))
				if e.attach in [3, 5]:
					# the same number by chance as in fx_eval.gd
					var share := float(e.p.attach[3])
					if share <= 0.0:
						share = Eval.chance(e.seed_ * 65599 + e.made, 11)
					e.shares.append(share)
					e.betweens.append(_hook(e).lerp(_far_end(e), share))
			e.first_end = minf(e.first_end, birth + life)
		# the wait starts again at the picture it ended in, 30 a second: 0.04 s = every second one (skill_005_02 layer 8
		# part 13)
		e.next = INF if e.every < 0.0 else ceilf(e.next * 30.0 - 0.01) / 30.0 + maxf(e.every + rng.randf()
				* e.every_more, 1.0 / 30.0)

func _clear(e: Part) -> void:
	var left := PackedFloat32Array()
	var places := PackedVector3Array()
	var turns := PackedInt32Array()
	var shares := PackedFloat32Array()
	var betweens := PackedVector3Array()
	e.first_end = INF
	if time < e.over + STEP - HAIR:
		for i in range(0, e.pics.size(), 4):
			if e.stays and e.over == INF and time >= e.stop:
				e.pics[i + 2] = minf(e.pics[i + 2], maxf(e.stop - e.pics[i + 1], 0.0) + e.own_out)
			if time - e.pics[i + 1] >= e.pics[i + 2] - HAIR:
				continue
			left.append_array(e.pics.slice(i, i + 4))
			turns.append(e.turns[i / 4])
			if e.left:
				places.append(e.places[i / 4])
				if not e.shares.is_empty():
					shares.append(e.shares[i / 4])
					betweens.append(e.betweens[i / 4])
			e.first_end = minf(e.first_end, e.pics[i + 1] + e.pics[i + 2])
	e.pics = left
	e.places = places
	e.shares = shares
	e.betweens = betweens
	e.turns = turns

## Moves the effect on
func advance(dt: float) -> void:
	time += dt
	own_here = global_transform
	unit = own_here.basis.get_scale().x
	if ending and ended < 0.0:
		ended = time
		for e: Part in parts + lights:
			e.stop = minf(e.stop, time + e.linger)
			if e.life <= 0.0 and not _pictures_stay(e.p):
				e.over = minf(e.over, time + e.linger + e.part_out)
	for e in parts:
		# first out, then in: the number at once counts only those still there
		if not e.pics.is_empty() and (time >= e.first_end - 0.001 or time >= e.over + STEP - HAIR
				or (e.stays and time >= e.stop)):
			_clear(e)
		if time >= e.next - HAIR:
			_emit(e)

## the effect began while a hit held everything still: the waits of its parts begin a step later, only what comes at
## once is not touched (the bright burst and the sparks of a hit)
func hold() -> void:
	held = true
	for e: Part in parts + lights:
		if float(e.p.delay) > 0.0 and e.next == float(e.p.delay):
			e.next += STEP
			e.delay += STEP
			e.bits_held = 131072
			if e.life > 0.0:
				e.until += STEP
				e.stop += STEP
				if e.over < INF:
					e.over += STEP

## the cells the game has drawn by chance, [layer, part, cell] each, counted from 0 in the file: the word of the big
## letters at a hit. It tells them only while a part shows one picture; several draw their own again. Another layer can
## have the same number and be meant instead, so only a part that has cells to choose from takes one
func draw_cells(told: Array) -> void:
	for e in parts:
		if e.cell >= 0 and e.pics.size() > 4:
			e.cell = -1
	for c: PackedByteArray in told:
		if c[0] == int(layer.number):
			for e in parts:
				if e.order == c[1] + 1 and e.pics.size() <= 4 and int(e.p.tracks.texture[0].value[2]) > 0:
					e.cell = c[2]

## which picture a 3D shape shows now
func look(e: Part) -> RID:
	if e.film.is_empty():
		return e.tex
	return e.film[int(maxf(time - e.delay, 0.0) * e.film_speed + 0.001) % e.film.size()]

## where the first picture on show begins in e.pics, -1 = none
func first(e: Part) -> int:
	if e.begun == looks:
		return e.begins
	e.begun = looks
	e.begins = -1
	for i in range(0, e.pics.size(), 4):
		if time >= e.pics[i + 1] - HAIR and time - e.pics[i + 1] < e.pics[i + 2] - HAIR:
			e.begins = i
			break
	return e.begins

## how far away the part is along the view, for the order; ahead = where the camera looks, i = its first picture on show
func far(e: Part, i: int, eye: Vector3, ahead: Vector3) -> float:
	var again := e.placed == looks
	e.placed = looks
	if not again or e.face == 9:
		e.framed = false
	if e.moves and not again:
		var keeps := e.bits & 32768 != 0
		var clock := (e.pics[i + 3] if keeps else time + lead) - e.delay
		if e.ribbon > 0.0:
			clock = (e.pics[i + 3] if keeps else time) - e.pics[i + 1]
		var o := Eval.track(e.p, "track1", e.seed_ * 65599 + int(e.pics[i]) + 1 if keeps or e.ribbon > 0.0 else e.seed_,
				maxf(clock, 0.0))
		e.place = _place(e, Vector3(o.x, o.y, o.z))
	# the game sorts by a point ten times as far out as the part really is: its offset without the tenth, the layer's
	# scale and the size, always turned by the effect's own direction too, also where the part points by the world, a
	# body point or the camera
	var o := (e.places[i / 4] if e.left else _hook(e)) - eye
	if e.place != Vector3.ZERO and float(layer.scale) != 0.0:
		var out := e.place / (0.1 * float(layer.scale))
		if e.way_kept and e.face < 6:
			out = e.way * out
		else:
			if e.face >= 8:
				if not e.framed:
					e.frame = _frame(e)
					e.framed = true
				out = e.frame.basis.orthonormalized() * out
			out = own_here.basis.orthonormalized() * out
		o += out
	# one behind the camera comes before all others (the game divides by the depth), of several the nearest first
	var deep := o.dot(ahead)
	return snappedf(deep if deep >= 0.0 else deep + 1e4, 0.001) + e.front

## how a part is turned: like the blow, like the world, like the body point it hangs on or towards the camera
func _frame(e: Part) -> Transform3D:
	if e.way_kept:
		return Transform3D(e.way.scaled(Vector3.ONE * unit), _spot(e, 0))
	var d := Vector3.ZERO
	if e.face == 8 and owner_man >= 0 and point.is_valid():
		# the game's rule, whatever the part hangs on: from the first to the second of two points of their own (Goku's
		# flames: from the middle of his feet to the neck); one alone: its z, the second alone: its z the other way
		# round
		var two: Array = e.p.get("points", [0, 0])
		if two[0] != two[1] and two[0] != 0 and two[1] != 0:
			var from: Vector3 = point.call(owner_man, int(two[0]))
			var to: Vector3 = point.call(owner_man, int(two[1]))
			if from != Vector3.INF and to != Vector3.INF:
				d = (to - from).normalized()
		elif two[0] == 0 and two[1] != 0:
			d = -point_way.call(owner_man, int(two[1]))
		else:
			d = point_way.call(owner_man, int(two[0]))
		if d != Vector3.ZERO:
			d = (d + going * float(e.p.get("trail", 0.0))).normalized()
	elif e.face == 9:
		d = (camera_at - _hook(e)).normalized()
	if d != Vector3.ZERO:
		var side := Vector3.UP.cross(d)
		side = side.normalized() if side.length() > 0.01 else Vector3.RIGHT
		return Transform3D(Basis(side, d.cross(side), d) * unit, _spot(e, 0))
	return Transform3D(Basis.IDENTITY.scaled(Vector3.ONE * unit) if e.face in [6, 7] else own_here.basis, _spot(e, 0))

## A ribbon (byte +0x319 = 2) is drawn along the way its place has gone: a point more every so many seconds, at least
## one step apart, each stays for the life its pictures have in the file. Steps that were not seen lie evenly between
func _trail(e: Part) -> void:
	if time < e.stop and not e.pics.is_empty() and time >= e.pics[1] - HAIR:
		var h := _frame(e)
		var at := h.basis * e.place + _hook(e)
		var gap := ceilf(maxf(e.p.every * 30.0, 1.0) - 0.01) / 30.0
		var last := e.trail[-1] if not e.trail.is_empty() else Vector4(at.x, at.y, at.z, time - gap)
		var many := mini(int((time - last.w) / gap + 0.01), 256)
		for i in many:
			var k := (i + 1.0) / many
			var o := Vector3(last.x, last.y, last.z).lerp(at, k)
			e.trail.append(Vector4(o.x, o.y, o.z, last.w + gap * (i + 1)))
	while not e.trail.is_empty() and (time - e.trail[0].w >= e.ribbon - HAIR or e.trail.size() > 256):
		e.trail.pop_front()

## the pieces of a ribbon, one between each two points: adds an entry for the running part (head()) and one picture for
## each. A ribbon with only one point is not drawn
func pieces(e: Part, heads: PackedFloat32Array, pics: PackedFloat32Array) -> int:
	_trail(e)
	var n := e.trail.size() - 1
	if n < 1 or first(e) < 0:
		return 0
	var one := head(e).duplicate()
	var strips := 1 + int(e.p.get("crossed", 0))   # the second one stands across the first
	for s in strips:
		for i in n:
			var a := e.trail[i]
			var b := e.trail[i + 1]
			one[15] = e.bits | 16384
			for k in 3:
				one[20 + k] = a[k]
				one[24 + k] = b[k]
			one[28] = float(n - 1 - i) / n   # the new end is the upper end of the picture
			one[29] = 1.0 / n
			one[30] = s
			# size and colour are those it had when it was put there
			one[31] = maxf((a.w + b.w) * 0.5 - e.pics[1], 0.0)
			heads.append_array(one)
			pics.append_array([e.pics[0], e.pics[1], e.pics[2], e.pics[3]])
	return strips * n

## how strong a part is now, 0 to 1
func _strength(e: Part) -> float:
	# a part comes up over part_in seconds, stays for life and goes out over part_out; one without a life of its own
	# goes out like that when its layer or the effect ends
	var t := time - e.delay
	var s := clampf(t / e.part_in, 0.0, 1.0) if e.part_in > 0.0 else 1.0
	if e.part_out > 0.0:
		if e.life > 0.0:
			s *= clampf((e.whole - t) / e.part_out, 0.0, 1.0)
		elif time > e.stop:
			s *= clampf(1.0 - (time - e.stop) / e.part_out, 0.0, 1.0)
	return s

## what fx_eval.gd needs of a running part in this frame, 8 x 4 numbers: three rows of its place and turn; time,
## how far each picture of a part that stays behind lies from where the part is now, 4 numbers a picture as in pics;
## written into out from the number at on
func ways(e: Part, out: PackedFloat32Array, at: int) -> void:
	if e.left:
		var o := _hook(e)
		var between := not e.shares.is_empty()
		var end_ := _far_end(e) if between else o
		for i in e.places.size():
			var w := e.betweens[i] - o.lerp(end_, e.shares[i]) if between else e.places[i] - o
			out[at + 4 * i] = w.x
			out[at + 4 * i + 1] = w.y
			out[at + 4 * i + 2] = w.z

## strength, place in the book, bits; colour, size; first body point, seed; second body point, flags; nothing, or for a
## beam where it began and how many pictures it is made of
func head(e: Part) -> PackedFloat32Array:
	if e.headed != looks or e.face == 9:
		e.head = _head(e)
		e.headed = looks
	return e.head

func _head(e: Part) -> PackedFloat32Array:
	var h := e.frame if e.framed else _frame(e)
	var b := h.basis
	var o := h.origin
	var w := Vector3.ZERO
	var z := Vector3.ZERO
	var s := _strength(e)
	if e.attach == 1:
		o = _hook(e)
	elif e.attach == 5:
		z = h.affine_inverse() * _spot(e, 1)
	elif e.attach >= 2:   # tied to a body point, 3 = somewhere between two
		w = _spot(e, 2)
		if w == Vector3.INF:
			w = Vector3.ZERO
		else:
			var back := h.affine_inverse()
			z = back * _spot(e, 3) if e.attach == 3 and _spot(e, 3) != Vector3.INF else Vector3.ZERO
			w = back * w
	var more := Vector4.ZERO
	if e.bits & 8192:
		# from the effect's place to its second one, or from one body point to another
		var start_ := h.origin
		o = _spot(e, 1)
		if int(e.p.get("ends", 0)) == 1:
			var two := [_spot(e, 2), _spot(e, 3)]
			if not Vector3.INF in two:
				start_ = two[0]
				o = two[1]
		h.origin = o
		start_ = h.affine_inverse() * start_
		w = Vector3.ZERO
		z = Vector3.ZERO
		more = Vector4(start_.x, start_.y, start_.z, maxi(int(e.p.count[1]), 1))
	elif e.bits & 65536:
		var way_ := h.affine_inverse() * _spot(e, 1) - h.affine_inverse() * o
		more = Vector4(way_.x, way_.y, way_.z, 0.0)
	return PackedFloat32Array([b.x.x, b.y.x, b.z.x, o.x, b.x.y, b.y.y, b.z.y, o.y, b.x.z, b.y.z, b.z.z, o.z, time, s,
			e.book, e.bits | (262144 if lead > 0.0 else 0), tint.x, tint.y, tint.z, unit, w.x, w.y, w.z, e.seed_, z.x, z.y, z.z, e.flags | (e.cell + 1) << 8, more.x, more.y, more.z, more.w])

## On the main thread. Parts keep their file order even when several layers have the same number.
static var offsets := {}   # file path -> places in the book, counted in fours

static func enter(file: Dictionary) -> void:
	var path: String = file.book_path
	var places: PackedInt32Array = offsets.get(path, PackedInt32Array())
	var i := 0
	for l in file.layers:
		for p in l.parts:
			if not p.has("entry"):
				continue
			if i == places.size():
				places.append(book.size() / 4)
				book.append_array(p.entry)
			p["at"] = places[i]
			p.erase("entry")
			i += 1
	offsets[path] = places

## works out the fixed numbers of every part of a file; may run on the thread that reads it. The tracks that only
## the graphics card needs are in those numbers then and go: more than half of what the files take in memory
static func ready(file: Dictionary) -> void:
	for l in file.layers:
		for p in l.parts:
			if int(p.kind) & 0x800 == 0:
				p["entry"] = Eval.entry(l, p)
			for n: String in p.tracks.keys():
				if n not in (["track1", "track8", "track9"] if int(p.kind) & 0x800 else ["track1", "texture"]):
					p.tracks.erase(n)

## Parts of kind 0x800 are lights, not pictures. The ones that are on now, for lamps.gd. Track 8: reach, first number of
## the fall-off, strength; track 9: colour. The limits and the whole numbers of the colour are the game's.
var light_priority := 20   # the game's own number for this effect, when the block tells it
var lights: Array[Part] = []

func lamps() -> Array[Dictionary]:
	var out: Array[Dictionary] = []
	for e in lights:
		if time < e.delay or time >= e.over:
			continue
		var own := e.seed_ * 65599 + 1
		var n := Eval.track(e.p, "track8", own, time - e.delay)
		var c := Eval.track(e.p, "track9", own + 1, time - e.delay).clamp(Vector4.ZERO,
				Vector4.ONE * 255.0).floor() / 255.0
		var f := c.w * clampf(n.z, 0.0, 2.0) * _strength(e)
		var h := _frame(e)
		var o := _hook(e)
		# the game does not turn a light's distance from its place with the effect, only by the way the light itself has
		var turn := h.basis if e.face in [8, 9] else Basis.IDENTITY.scaled(Vector3.ONE * unit)
		var k := Eval.track(e.p, "track1", own, time - e.delay)
		out.append({"at": turn * _place(e, Vector3(k.x, k.y, k.z)) + o, "range": clampf(n.x, 10.0, 100.0),
				"color": Vector4(c.x * f, c.y * f, c.z * f, 1.0),
				"falloff": Vector4(clampf(n.y, 0.0, 0.1), 0.0, 0.001, 1.0), "priority": light_priority})
	return out

var effect_name := ""   # for the 3D shapes: effects/<set>/<effect>_mNN.shape.json
static var _files := {}   # pictures and shapes stay loaded until a match without their characters is prepared

func texture(n: int) -> Texture2D:
	var short := tex_dir + str(n)
	if not _named.has(short):
		_named[short] = "%s/%03d.dds" % [tex_dir, n]
	return _dds(_named[short])

static var _named := {}   # folder and number -> path, so that no text is built for every picture

func _dds(path: String) -> Texture2D:
	return shared(path)

static func shared(path: String) -> Texture2D:   # one texture for everybody who draws this picture
	if not _files.has(path):
		keep(path, picture(path))
	return _files[path]

static func picture(path: String) -> Image:
	var bytes := FileAccess.get_file_as_bytes(path)
	var im := _read(bytes, path)
	im.set_meta("mark", HdPack.mark(bytes, "effect "))
	return im

static func _read(bytes: PackedByteArray, path: String) -> Image:
	if HdPack.enabled:
		var hd := HdPack.picture(bytes, path)
		if hd != null:
			return hd
	var im := Image.new()
	im.load_dds_from_buffer(bytes)
	# Godot ignores DXT1's see-through dots (stones and scraps became black squares); unpacked they are kept
	if im.get_format() == Image.FORMAT_DXT1:
		im.decompress()
	return im

static func paths() -> Dictionary:   # of what is there: a copy, for the readers on their threads
	var there := {}
	for path: String in _files:
		there[path] = true
	return there

static func loaded() -> Array:
	return _files.values()

static func keep(path: String, im: Image) -> void:   # a picture that was read ahead
	if not _files.has(path):
		var mark: String = im.get_meta("mark", "")
		var have := HdPack.same(mark)
		_files[path] = have if have != null else HdPack.keep(mark, ImageTexture.create_from_image(im))

## folders = where the pictures and shapes that stay are
static func keep_only(folders: Array) -> void:
	for have: Dictionary in [_files, meshes]:
		for path: String in have.keys():
			if not folders.any(func(f): return path.begins_with(f)):
				have.erase(path)

static var meshes := {}   # shape file -> its corners, 5 numbers each, three a triangle

func shape(n: int) -> String:
	var path := "%s/../%s_m%02d.shape.json" % [tex_dir, effect_name, n]
	if not meshes.has(path):
		if not FileAccess.file_exists(path):
			return ""
		meshes[path] = corners(path)
	return path if not meshes[path].is_empty() else ""   # empty: the file cannot be read

static func corners(path: String) -> PackedFloat32Array:
	var d: Variant = JSON.parse_string(FileAccess.get_file_as_string(path))
	var f := PackedFloat32Array()
	if d == null:
		print("cannot be read: ", path)
		return f
	for x in d.triangles:
		for k in 3:
			var i := int(x[k])
			f.append_array([d.positions[i][0], d.positions[i][1], d.positions[i][2], d.uvs[i][0], d.uvs[i][1]])
	return f
