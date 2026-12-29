extends Node3D
## The effects the game has running (ll_fx records of live_link.h), played with the converted effect files
## (export_effects.py).
## One record = one effect, 96 bytes, by offset: 0 running number, 4 began (bit n = the layers numbered n have
## started), 8 flags (2 = running out, 0x100 = hangs on a blast or shot of its own, 0x200 = another fighter's), 12 owner
## (1 + its fighter's place, 0 = none), 16 name (32 bytes), 48 colour, 60 size, 64 place, 76 roll, 80 direction, 92
## clock (30 = one second, its speed is in it).
const Effect := preload("res://effect.gd")
const Lamps := preload("res://lamps.gd")
const RECORD := 96
## an effect of clock 1 is new: its pictures are one step (30 a second) younger than the clock (Sasuke's fireball: clock
## 17, sizes of 16). FX_LAG=2 for saved moments whose draw list is a picture older
var LAG := float(OS.get_environment("FX_LAG")) if OS.get_environment("FX_LAG") != "" else 1.0
var point := Callable()
var point_way := Callable()
var scene_models := {}   # number of a character -> its scene model; for point() such a model is 1000 + that number
# [number, model, the game's own mark of that figure] of each second figure of a fighter; for point() 2000 + its place
# in here
var clones := []
var dir := ""
var files := {}
var running := {}
var missing := {}

func library(name_: String) -> Dictionary:
	if not files.has(name_):
		files[name_] = {}
		var who := RegEx.create_from_string("_([0-9]{3})(_|$)").search(name_)
		for s in ["shared", who.get_string(1) if who else ""]:
			var path: String = dir + s + "/" + name_ + ".json"
			if s != "" and FileAccess.file_exists(path):
				files[name_] = _file(path, s)
				Effect.enter(files[name_])
				break
		if files[name_].is_empty():
			missing[name_] = true
			print("effect not converted: ", name_)
	return files[name_]

static func _file(path: String, set_: String) -> Dictionary:
	var f := {"set": set_, "scale": 1.0}
	f.merge(JSON.parse_string(FileAccess.get_file_as_string(path)), true)
	f["book_path"] = path.simplify_path()
	Effect.ready(f)
	return f

## Reads everything of one set ("shared" or a fighter's number) ahead on a thread of its own, so that the first
## explosion does not stop the picture (45 ms without it)
var ahead := {}
var jobs := []

func warm(set_: String) -> void:
	if ahead.has(set_):
		return
	ahead[set_] = true
	if DirAccess.dir_exists_absolute(dir + set_):
		var t0 := Time.get_ticks_msec()
		jobs.append(WorkerThreadPool.add_task(_read_ahead.bind(set_, Effect.paths()), false))
		if TIMING:
			WorkerThreadPool.wait_for_task_completion(jobs.pop_back())
			print("read ahead: set ", set_, " ", Time.get_ticks_msec() - t0, " ms on its thread")

func picture(n: int) -> Texture2D:
	return Effect.shared(dir + "shared/tex/%03d.dds" % n)

func _read_ahead(set_: String, there: Dictionary) -> void:
	for f in DirAccess.get_files_at(dir + set_ + "/tex"):
		if f.ends_with(".dds") and not there.has(dir + set_ + "/tex/" + f):
			while waiting > SHELF_MOST and not enough and not TIMING:
				OS.delay_msec(2)
			if enough:
				return
			var im := Effect.picture(dir + set_ + "/tex/" + f)
			_put(0, dir + set_ + "/tex/" + f, im)
	for f in DirAccess.get_files_at(dir + set_):
		if f.ends_with(".shape.json"):
			_put(1, dir + set_ + "/tex/../" + f, Effect.corners(dir + set_ + "/" + f))
		elif f.ends_with(".json"):
			_put(2, f.get_basename(), _file(dir + set_ + "/" + f, set_))

var shelf := []
const SHELF_MOST := 48   # pictures read and not taken over yet: the readers wait at more
var waiting := 0
var enough := false   # the readers stop where they are
var lock := Mutex.new()

func _put(kind: int, path: String, x: Variant) -> void:
	lock.lock()
	shelf.append([kind, path, x])
	waiting = shelf.size()
	lock.unlock()

## takes over what the thread has read, at most 3 ms a picture
func _take() -> void:
	var t0 := Time.get_ticks_usec()
	while TIMING or Time.get_ticks_usec() - t0 < 3000:
		lock.lock()
		if shelf.is_empty():
			lock.unlock()
			break
		var x: Array = shelf.pop_back()
		waiting = shelf.size()
		lock.unlock()
		_have(x[0], x[1], x[2])

func _have(kind: int, path: String, x: Variant) -> void:
	if kind == 0:
		Effect.keep(path, x)
	elif kind == 1:
		Effect.meshes[path] = x
	elif not files.has(path):
		Effect.enter(x)
		files[path] = x

func _exit_tree() -> void:
	enough = true
	for j in jobs:
		WorkerThreadPool.wait_for_task_completion(j)

## Everything the first effects would else stop the picture for. sets = "shared" and the numbers of the fighters and
## Supports that take part. load_ahead: call it for every picture until it says true: files read, pictures on the
## graphics card, the pass and its programs made. Needs no 3D picture. try_out: then once, with the 3D picture on: the
## next picture draws every texture, blend and shape once, too small to be seen
func load_ahead(sets: Array, cam: Camera3D) -> bool:
	if sets != prepared:
		if jobs.any(func(j): return not WorkerThreadPool.is_task_completed(j)):
			enough = true
			return false
		if enough:   # they were stopped on the way: read again
			ahead.clear()
			enough = false
		_keep_only(sets)
		prepared = sets.duplicate()
	for s: String in sets:
		warm(s)
	if pass_ == null:
		pass_ = _pass_of(cam)
	_take()
	if jobs.any(func(j): return not WorkerThreadPool.is_task_completed(j)):
		return false
	# Once the readers have finished, nothing more can arrive.
	lock.lock()
	var empty := shelf.is_empty()
	lock.unlock()
	return empty

var prepared := []   # the sets of the last load_ahead

## A new match: what only the characters of the one before used goes. The book keeps its numbers (they are small, and a
## file that comes back finds its old places).
func _keep_only(sets: Array) -> void:
	for k in running:
		running[k].spot.queue_free()
	running.clear()
	for p in passes.values():
		p.runs = []
		p.many = 0
		p.trial = []   # its pictures may be gone in a moment
	clones.clear()
	stood.clear()
	if not shelf.is_empty():   # read but not taken over: its sets are read again
		shelf.clear()
		waiting = 0
		ahead.clear()
	for s in ahead.keys():
		if not sets.has(s):
			ahead.erase(s)
	for n in files.keys():
		if not files[n].is_empty() and not sets.has(files[n].set):
			files.erase(n)
	Effect.keep_only(sets.map(func(s): return dir + s + "/"))

func try_out(on := pass_) -> void:
	var trial := []
	var keys := Effect.meshes.keys()
	var n := 0
	for t: Texture2D in Effect.loaded():
		trial.append([0, 1, t.get_rid(), "", [0, 1, 3, 2][n % 4], [1, 0x21, 2][n % 3]])
		n += 1
	if trial.is_empty():
		return
	for k: String in keys:
		trial.append([0, 1, trial[0][2], k, 1, 1])
	on.book = Effect.book
	on.trial = trial

func stop_trying() -> void:
	for p in passes.values():
		p.trial = []

func tried() -> bool:
	return pass_ != null and pass_.trial.is_empty()

# FX_TIME, for measuring: the script's share of a frame (middle, longest) and the graphics card's, every 40 frames, and
# every single frame over FX_TIME ms (over 6 ms with FX_TIME=1)
var SHOW := 6.0 if OS.get_environment("FX_TIME") == "1" else float(OS.get_environment("FX_TIME"))
var cost := []
var TIMING := OS.get_environment("FX_TIME") != ""

# where the block says which layers of each effect run (64 numbers, one bit a layer), then which of them run out
const LAYERS := 149168
# and the two places of each effect, 6 floats
const PLACES := 149968
# 32 bytes an effect: how many steps after it each of its layers started, 254 = not yet, 255 = unknown
const LATE := 153712
const MORE := 156080   # how many effects there are after the first 64, then from + 16 their lists
const PICKS := 153440   # the cells the game has drawn by chance: how many, then from + 16: effect, layer, part, cell

## b = the block of the running game, at = where its effect records begin, n = how many
func show_effects(b: PackedByteArray, at: int, n: int, cam: Camera3D) -> void:
	if not TIMING:
		_take()
		_show(b, at, n, cam)
		return
	_take()
	var t0 := Time.get_ticks_usec()
	_show(b, at, n, cam)
	cost.append((Time.get_ticks_usec() - t0) / 1000.0)
	if cost[-1] > SHOW:
		print("  effects took %.1f ms at call %d, pictures %d" % [cost[-1], cost.size(), pass_.many])
	if cost.size() == 40:
		cost.sort()
		print("effects script ms: middle %.2f, one in twenty over %.2f, longest %.2f; effect pictures now %d; card %.2f ms"
				% [cost[20], cost[37], cost[39], pass_.many, pass_.card_ms])
		cost = []

## how far each fighter goes in one of the game's steps: what trails behind him leans by it. The game adds this world
## step to a way in the fighter's own axes and turns the sum with him, so here the step is turned once by his turn
var going := {}
var were := {}
var who := []   # the number of each fighter in the list: the list can change its order
var chars := []   # and which character each is
var were_at := 0

func _steps(b: PackedByteArray) -> void:
	var now := b.decode_u32(12)
	if now == were_at:
		return
	var out := clampi(b.decode_s32(24), 0, 8)
	who.clear()
	chars.clear()
	for i: int in were.keys():
		if i >= out:
			were.erase(i)
			going.erase(i)
	for i in out:
		who.append(b.decode_s32(112 + 96 * i))
		chars.append(b.decode_s32(112 + 96 * i + 8))
		var o := 112 + 96 * i + 40
		var at := Vector3(-b.decode_float(o), b.decode_float(o + 4), b.decode_float(o + 8))
		var step: Vector3 = (at - were.get(i, at)) / maxi(now - were_at, 1)
		# more than 2 m: put somewhere else, no step
		going[i] = Basis(Vector3.UP, -b.decode_float(o + 16)) * step if step.length() < 2.0 else Vector3.ZERO
		were[i] = at
	were_at = now

## An effect of no fighter hangs on the clone it began at (the smoke of Naruto's clones), also when that one runs on or
## is gone: the model of a clone that left keeps its last place and pose
var stood := {}   # the clones seen so far, by the number of their node

## the fighter at a place, whatever its height, -1 = nobody
func _who_stands(here: Vector3) -> int:
	var man := -1
	var near := 0.5
	for i: int in were:
		var far := Vector2(were[i].x - here.x, were[i].z - here.z).length()
		if far < near:
			near = far
			man = i
	return man

## where the fighter an effect was found at is in the list now, -1 = nobody or gone
func _stands(r: Dictionary) -> int:
	if not r.has("stands"):
		return -1
	if r.stands[0] >= who.size() or who[r.stands[0]] != r.stands[1]:
		r.stands[0] = who.find(r.stands[1])
		if r.stands[0] < 0:
			r.erase("stands")
			return -1
	return r.stands[0]

func _clone(r: Dictionary, set_: String, here: Vector3) -> int:
	if not r.has("clone"):
		var near := 2.0   # the haze of a second figure is as high as his chest
		for all: Array in [clones, stood.values()]:   # first those that are out now
			for c in all:
				if c[0] != set_ or not is_instance_valid(c[1].spot):
					continue
				var to_: Vector3 = here - c[1].spot.global_position
				var far := to_.length()
				if far < near and Vector2(to_.x, to_.z).length() < 1.0:
					near = far
					r.clone = c[1].spot.get_instance_id()
					r.mark = c[2]
			if r.has("clone"):
				break
	if not r.has("clone") or not is_instance_id_valid(r.clone):
		return -1
	# the figures are listed anew in every step: when one goes, the next one may get its model
	for k in clones.size():
		if clones[k][2] == r.mark and not r.has("alone"):
			r.clone = clones[k][1].spot.get_instance_id()
			return 2000 + k
	r.alone = true
	for c in clones:
		if c[1].spot.get_instance_id() == r.clone:
			for e in r.nodes:
				e.stand_still()
			return -1
	clones.append(stood[r.clone])   # the list is made anew for every picture
	return 1999 + clones.size()

func _show(b: PackedByteArray, at: int, n: int, cam: Camera3D) -> void:
	var picks := {}   # number of the effect -> [layer, part, cell] each
	for k in clampi(b.decode_s32(PICKS), 0, 32) if b.size() >= PICKS + 272 else 0:
		var p := PICKS + 16 + 8 * k
		picks.get_or_add(b.decode_u32(p), []).append(b.slice(p + 4, p + 7))
	for k in stood.keys():
		if not is_instance_id_valid(k):
			stood.erase(k)
	for c in clones:
		stood[c[1].spot.get_instance_id()] = c
	var seen := {}
	Effect.camera_at = cam.global_position   # before the parts begin: some keep the way to it for good
	_steps(b)
	# the effects after the first 64 stand at the end of the newest blocks, each list by itself as at the front
	var more := clampi(b.decode_s32(MORE), 0, 64) if n == 64 and b.size() >= MORE + 16 + 64 * 160 else 0
	for i in n + more:
		var o := at + RECORD * i
		var layers_at := LAYERS + 4 * i
		var places_at := PLACES + 24 * i
		var late_at := LATE + 32 * i
		if i >= n:
			var k := i - n
			o = MORE + 16 + RECORD * k
			layers_at = MORE + 16 + 64 * RECORD + 4 * k
			places_at = MORE + 16 + 64 * (RECORD + 8) + 24 * k
			late_at = MORE + 16 + 64 * (RECORD + 32) + 32 * k
		var id := b.decode_u32(o)
		var began := b.decode_u32(o + 4)
		var all_begun := began
		var name_ := b.slice(o + 16, o + 48).get_string_from_ascii().get_slice("_PS3", 0)
		# what comes at a hit is on its clock at once, all others are a step behind it
		var hit := name_.begins_with("hit_") or name_.trim_prefix("distinctive_").begins_with("rendition_") \
				or name_.begins_with("exp_resident_")
		var time := maxf(b.decode_float(o + 92) - (0.0 if hit else LAG), 0.0) / 30.0
		var key := "%d %s" % [id, name_]
		seen[key] = true
		if not running.has(key):
			running[key] = {"began": 0, "time": 0.0, "other": false, "other_right": false, "hidden": false,
					"nodes": [], "spot": Node3D.new()}
			add_child(running[key].spot)
		var r: Dictionary = running[key]
		var f := library(name_)
		if f.is_empty():
			continue
		# place: the game's x is the other way round; its direction is the way of the blow (our +Z), roll turns round it
		var d := Vector3(-b.decode_float(o + 80), b.decode_float(o + 84), b.decode_float(o + 88))
		d = d.normalized() if d.length() > 0.01 else Vector3.BACK
		# loose: hangs on a blast or shot of its own; nowhere: the game gave no direction
		var loose := b.decode_u32(o + 8) & 0x100 != 0
		var nowhere := d == Vector3.BACK
		var side := Vector3.UP.cross(d)
		side = side.normalized() if side.length() > 0.01 else Vector3.RIGHT
		# the game changes the size as it runs: 0 = hidden (what has hit, a ball that has gone off). Nothing of it is
		# drawn then, but it goes on; its lights stay, the game does not ask for the size there
		var size := maxf(b.decode_float(o + 60), 0.001)
		# without flag 8 it is not drawn either: the glow round a fighter who has vanished for a moment
		r.hidden = b.decode_float(o + 60) < 0.001 or b.decode_u32(o + 8) & 8 == 0
		var way := Basis(side, d.cross(side), d)
		way = Basis(d, -b.decode_float(o + 76)) * way
		# its own place (a hand) and the second one (the shot that left it): the record has only the one of the two that
		# moves. A block without both: the first is where it was before the shot left
		var here := Vector3(-b.decode_float(o + 64), b.decode_float(o + 68), b.decode_float(o + 72))
		if b.size() >= PLACES + 24 * 64:
			var q := places_at
			here = Vector3(-b.decode_float(q), b.decode_float(q + 4), b.decode_float(q + 8))
			var other := Vector3(-b.decode_float(q + 12), b.decode_float(q + 16), b.decode_float(q + 20))
			# the dust that whirls up round a fighter (environment_03) names no fighter and has no place of its own,
			# only the second one: a body point of the fighter who stands there
			if here == Vector3.ZERO and other != here:
				here = other
				var near := -1 if r.has("stands") else _who_stands(here)
				if near >= 0:
					r.stands = [near, who[near]]
			# the same as its own place = none just now: a beam's shot ends at each hit and the next one starts a step
			# or more later, and until then its far end stays where it was
			if other != here:
				r.shot = other
			r.second = r.get("shot", here)
		elif loose and b.decode_u32(o + 8) & 0x800 == 0:
			r.second = here
			here = r.get("first", here)
		elif not loose:
			r.second = here
		r.first = here
		if not r.has("second"):
			r.second = here
		r.spot.global_transform = Transform3D(way, here)
		# another fighter's: its flashes and colour discs over the whole picture (parts with an order mark) are only for
		# the one who made them
		r.other = b.decode_u32(o + 8) & 0x200 != 0
		r.other_right = b.decode_u32(o + 8) & 0x400 != 0   # the same for the right half of a split screen
		var step := clampf(time - r.time, 0.0, 0.5)
		r.time = time
		# which layers the game still runs: of the others nothing is drawn, also when they are endless
		var told := b.size() >= LAYERS + 512
		var alive := b.decode_u32(layers_at) if told else -1
		var closing := b.decode_u32(layers_at + 256) if told else 0
		if told:
			for e in r.nodes:
				if alive & (1 << int(e.layer.number)) == 0:
					e.queue_free()
			r.nodes = r.nodes.filter(func(e): return not e.is_queued_for_deletion())
			# a layer that is gone may start again
			r.began &= alive
			began &= alive
		var late := b.slice(late_at, late_at + 32) if b.size() >= LATE + 2048 else PackedByteArray()
		if not late.is_empty():
			for l in f.layers:
				if late[int(l.number)] == 254:
					began &= ~(1 << int(l.number))
					# asked for, but its own clock stands still: it ends no other layer yet
					if alive & (1 << int(l.number)) != 0:
						all_begun &= ~(1 << int(l.number))
		var ending := b.decode_u32(o + 8) & 2 != 0
		var man := b.decode_u32(o + 12) - 1
		# belongs to no fighter, and its character has a scene model out: it hangs on that one's bones (Hiei's dragon)
		if man < 0 and f.set.is_valid_int() and scene_models.has(int(f.set)):
			man = 1000 + int(f.set)
		if man < 0:
			man = _stands(r)
		if man < 0:
			man = _clone(r, f.set, here)
		# belongs to nobody and has no place: its parts hang on the fighter whose file it is (the eyes a second figure
		# shows over the picture)
		if man < 0 and here == Vector3.ZERO and f.set.is_valid_int():
			man = chars.find(int(f.set))
		for l in f.layers:
			var bit := 1 << int(l.number)
			if began & bit == 0 or r.began & bit != 0:
				continue
			var e: Node3D = Effect.new()
			e.effect_name = name_
			if b.decode_u32(o + 8) >> 16 != 0:
				e.light_priority = b.decode_u32(o + 8) >> 16
			r.spot.add_child(e)
			e.start(l, dir + f.set + "/tex", id + r.nodes.size())
			# the file has a scale of its own (Goku's charge 0.8). It counts only for what follows a moving place, not
			# for what was put down once (0x800), hangs on a shot or has no direction (the explosion's file says 3.0)
			var put := loose or nowhere or b.decode_u32(o + 8) & 0x800 != 0
			e.own_scale = float(f.scale) if float(f.scale) > 0.0 and not put else 1.0
			e.second = r.second
			e.point = point
			e.point_way = point_way
			e.owner_man = man
			e.tint = Vector3(b.decode_float(o + 48), b.decode_float(o + 52), b.decode_float(o + 56))
			r.nodes.append(e)
		for e in r.nodes:   # a block without the running layers: layer 9 (19) is the end, the endless ones stop
			var number := int(e.layer.number)
			var over := closing & (1 << number) != 0 if told else (number % 10 != 9
					and began & (1 << (number / 10 * 10 + 9)) != 0)
			# the game's own rule: an endless layer ends when the layer with the number "ended_by" has begun. The block
			# alone does not tell it where a timed layer has the same number and still runs (Ace's burning fists)
			var by := int(e.layer.get("ended_by", -1))
			if by >= 0:
				over = over or all_begun & (1 << by) != 0
			# told layer by layer, that counts: the effect's own mark can come many steps before its layers close
			e.ending = ending and (not told or closing & (1 << number) != 0) or int(e.layer.endless) != 0 and over
			e.owner_man = man
			e.going = going.get(man, Vector3.ZERO)
			e.second = r.second
		r.began |= began
		# held still = a hundredth of a step each time, so just over a whole number (others run at 1.5 times the speed)
		var over_whole := fposmod(b.decode_float(o + 92), 1.0)
		if hit and over_whole > 0.004 and over_whole < 0.2:
			for e in r.nodes:
				if not e.held:
					e.hold()
		for e in r.nodes:
			e.draw_cells(picks.get(id, []))
		for e in r.nodes:
			e.scale = Vector3.ONE * size * e.own_scale
			var after := late[int(e.layer.number)] if not late.is_empty() else 255
			# the ages of its pictures are a step behind the effect's clock, the offset and size of its parts are not,
			# but for the first step of a layer
			# a whole step or none: that is what the drawing adds
			e.lead = 1.0 / 30.0 if not hit and b.decode_float(o + 92) > (after if after < 254 else 0) else 0.0
			e.advance(step if after >= 254 else clampf(time - after / 30.0 - e.time, 0.0, 0.5))
			if man >= 2000:
				e.remember()
	for k in running.keys():
		if not seen.has(k):
			running[k].spot.queue_free()
			running.erase(k)
	_light(b)
	if not split:
		draw(cam)

var remaster: RefCounted
var pass_: CompositorEffect   # fx_pass.gd, hung on the camera; in a split screen that of the left half
var passes := {}   # every camera's own, by the number of its node: its buffers are as big as the camera's picture
var split := false

## which cameras show the effects from now on. Two = a split screen, left and right: then show_effects() moves
## everything on as always but draws nothing, and draw() is to be called for each camera once it stands where it
## belongs. One: show_effects() draws
func set_cameras(cams: Array) -> void:
	for id in passes.keys():
		if not is_instance_id_valid(id):
			passes.erase(id)
		elif not cams.any(func(c): return c.get_instance_id() == id):
			passes[id].runs = []
			passes[id].many = 0
	for c: Camera3D in cams:
		if not passes.has(c.get_instance_id()):
			try_out(_pass_of(c))
	split = cams.size() > 1
	pass_ = _pass_of(cams[0])

func _pass_of(cam: Camera3D) -> CompositorEffect:
	var id := cam.get_instance_id()
	if not passes.has(id):
		var soft_edge: bool = remaster != null and "FX_SOFT" in remaster.parts
		var centre_alpha: bool = soft_edge or (remaster != null and "FX_FULL" in remaster.parts)
		var p: CompositorEffect = preload("res://fx_pass.gd").new(centre_alpha, soft_edge)
		p.meshes = Effect.meshes
		var c := cam.compositor if cam.compositor != null else Compositor.new()
		c.compositor_effects = c.compositor_effects + [p]
		cam.compositor = c
		passes[id] = p
	return passes[id]

## the lamps of the effects, in the one scene that all cameras see
func _light(b: PackedByteArray) -> void:
	var lamps: Array[Dictionary] = []
	for k in running:
		for e in running[k].nodes:
			if not e.lights.is_empty() and (Lamps.placed or not e.effect_name.begins_with("map_")):
				lamps.append_array(e.lamps())
	if lamps.size() > Lamps.MOST:
		var order := range(lamps.size())
		order.sort_custom(func(i: int, k: int) -> bool: return (lamps[i].priority > lamps[k].priority
				if lamps[i].priority != lamps[k].priority else i < k))
		var best: Array[Dictionary] = []
		for i: int in order.slice(0, Lamps.MOST):
			best.append(lamps[i])
		lamps = best
	Lamps.set_all(lamps)
	Lamps.hear(b)

## hands every picture on show to fx_pass.gd, in the game's order: the far parts first (effect.gd, far), at the same
## distance record by record, layer by layer, part by part. right = for the right half of a split screen
func draw(cam: Camera3D, right := false) -> void:
	var on := _pass_of(cam)
	if not right:
		pass_ = on
		Effect.looks += 1
	Effect.camera_at = cam.global_position
	var list_ := []   # one entry for each running part: how far, running number, effect layer, part
	var turn := 0
	var eye := cam.global_position
	var ahead := -cam.global_basis.z.normalized()
	for k in running:
		var other: bool = running[k].other_right if right else running[k].other
		for e in running[k].nodes:
			for q in e.parts:
				if q.pics.is_empty() or running[k].hidden or other and int(q.p.get("front", 0)) != 0:
					continue
				var i: int = e.first(q)
				if i >= 0:
					list_.append([e.far(q, i, eye, ahead), turn + q.turns[i / 4], e, q])
			turn += 1000000
	list_.sort_custom(func(x, y): return x[0] > y[0] or x[0] == y[0] and x[1] < y[1])
	var heads := PackedFloat32Array()
	var pics := PackedFloat32Array()
	var ways := PackedFloat32Array()   # in the same order: how far each picture lies from its part
	var behind := []   # the parts that have such ways: effect layer, part, where its numbers begin
	var who := PackedInt32Array()
	var runs := []   # neighbours with the same picture, shape, blend and target are drawn in one go
	var n := 0
	var r := []
	var one := PackedInt32Array()
	for g in list_:
		var q: Effect.Part = g[3]
		var many := q.pics.size() / 4
		if q.ribbon > 0.0:
			var from := heads.size() / 32
			many = g[2].pieces(q, heads, pics)
			if many == 0:
				continue
			for i in many:
				who.append(from + i)
		else:
			one.resize(many)
			one.fill(heads.size() / 32)
			who.append_array(one)
			heads.append_array(g[2].head(q))
			pics.append_array(q.pics)
			if q.left:
				behind.append([g[2], q, 4 * n])
		var tex: RID = g[2].look(q)
		if n > 0 and r[2] == tex and r[3] == q.key and r[4] == q.blend and r[5] == q.to:
			r[1] += many
		else:
			r = [n, many, tex, q.key, q.blend, q.to]
			runs.append(r)
		n += many
	on.heads = heads.to_byte_array()
	ways.resize(4 * n)
	ways.fill(0.0)
	for g in behind:
		g[0].ways(g[1], ways, g[2])
	pics.append_array(ways)
	on.pics = pics.to_byte_array()
	on.who = who.to_byte_array()
	on.book = Effect.book
	on.runs = runs
	on.many = n
	if not right:
		shown = list_
	var v := cam.global_basis
	on.seen = PackedFloat32Array([eye.x, eye.y, eye.z, 0, v.y.x, v.y.y, v.y.z, 0, v.z.x, v.z.y, v.z.z, 0])

## what is on screen now, for finding out which part makes a wrong picture: with FX_LIST=1 live_play.gd calls list(),
## which prints every picture in the game's own form (middle, two sides, colour); FX_DUMP=file also writes the bare
## numbers
var shown := []

func list(_cam: Camera3D) -> void:
	var b: PackedByteArray = pass_.drawn()
	var n := 0
	if b.is_empty():
		return
	if OS.get_environment("FX_DUMP") != "":
		FileAccess.open(OS.get_environment("FX_DUMP"), FileAccess.WRITE).store_buffer(b)
	var f := b.to_float32_array()
	for g in shown:
		var q: Effect.Part = g[3]
		var pieces := maxi(q.trail.size() - 1, 0) * (1 + int(q.p.get("crossed", 0)))
		for i in pieces if q.ribbon > 0.0 else q.pics.size() / 4:
			var o := n * 24
			n += 1
			var x := Vector3(f[o], f[o + 1], f[o + 2])
			var y := Vector3(f[o + 4], f[o + 5], f[o + 6])
			var two := 2.0 if int(q.flags) & 17 else 1.0
			if x == Vector3.ZERO and y == Vector3.ZERO:
				continue
			print("%-16s L%d part %2d %s tex %d shape %d mid %6.2f %6.2f %6.2f  sides %.2f %.2f  colour (%d, %d, %d, %d)  level %.2f"
					% [g[2].effect_name, g[2].layer.number, q.order, ["mix", "add", "mix", "sub"][q.blend],
					q.p.tracks.texture[0].value[0], int(q.p.get("shape", -1)), -f[o + 12], f[o + 13], f[o
					+ 14], x.length() / two, y.length() / two, f[o + 16] * 128, f[o + 17] * 128, f[o + 18]
					* 128, f[o + 19] * 128, absf(x.cross(y).normalized().y)])
