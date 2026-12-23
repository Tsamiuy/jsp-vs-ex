extends Node3D
## The effects the game has running (ll_fx records of live_link.h), played with the converted effect files (export_effects.py).
## One record = one effect; bit n of "began" = the layers numbered n have started. Its clock already holds its speed.
const Effect := preload("res://effect.gd"); const RECORD := 96
## an effect of clock 1 is new: its pictures are one step (30 a second) younger than the clock (Sasuke's fireball: clock 17, sizes of 16). FX_LAG=2 for saved moments whose draw list is a picture older
var LAG := float(OS.get_environment("FX_LAG")) if OS.get_environment("FX_LAG") != "" else 1.0
var point := Callable(); var dir := ""; var files := {}; var running := {}; var missing := {}
func library(name_: String) -> Dictionary:
	if not files.has(name_):
		files[name_] = {}; var who := RegEx.create_from_string("_([0-9]{3})(_|$)").search(name_)
		for s in ["shared", who.get_string(1) if who else ""]:
			var path: String = dir + s + "/" + name_ + ".json"
			if s != "" and FileAccess.file_exists(path): files[name_] = _file(path, s); break
		if files[name_].is_empty(): missing[name_] = true; print("effect not converted: ", name_)
	return files[name_]
static func _file(path: String, set_: String) -> Dictionary:
	var f := {"set": set_, "scale": 1.0}; f.merge(JSON.parse_string(FileAccess.get_file_as_string(path)), true); Effect.ready(f); return f

## Reads everything of one set ("shared" or a fighter's number) ahead on a thread of its own, so that the first explosion does not stop the picture (45 ms before)
var ahead := {}; var jobs := []
func warm(set_: String) -> void:
	if ahead.has(set_): return
	ahead[set_] = true
	if DirAccess.dir_exists_absolute(dir + set_):
		var t0 := Time.get_ticks_msec(); jobs.append(WorkerThreadPool.add_task(_read_ahead.bind(set_), false))
		if TIMING: WorkerThreadPool.wait_for_task_completion(jobs.pop_back()); print("read ahead: set ", set_, " ", Time.get_ticks_msec() - t0, " ms on its thread")
func _read_ahead(set_: String) -> void:
	for f in DirAccess.get_files_at(dir + set_ + "/tex"):
		if f.ends_with(".dds"): var im := Effect.picture(dir + set_ + "/tex/" + f); _put(0, dir + set_ + "/tex/" + f, im)
	for f in DirAccess.get_files_at(dir + set_):
		if f.ends_with(".shape.json"): _put(1, dir + set_ + "/tex/../" + f, Effect.corners(dir + set_ + "/" + f))
		elif f.ends_with(".json"): _put(2, f.get_basename(), _file(dir + set_ + "/" + f, set_))
var shelf := []; var lock := Mutex.new()
func _put(kind: int, path: String, x: Variant) -> void: lock.lock(); shelf.append([kind, path, x]); lock.unlock()
## takes over what the thread has read, at most 3 ms a picture
func _take() -> void:
	var t0 := Time.get_ticks_usec()
	while not shelf.is_empty() and (TIMING or Time.get_ticks_usec() - t0 < 3000):
		lock.lock(); var x: Array = shelf.pop_back(); lock.unlock(); _have(x[0], x[1], x[2])
func _have(kind: int, path: String, x: Variant) -> void:
	if kind == 0: Effect.keep(path, x)
	elif kind == 1: Effect.meshes[path] = x
	elif not files.has(path): files[path] = x
func _exit_tree() -> void:
	for j in jobs: WorkerThreadPool.wait_for_task_completion(j)

## b = the records, n = how many
var SHOW := 6.0 if OS.get_environment("FX_TIME") == "1" else float(OS.get_environment("FX_TIME")); var cost := []; var TIMING := OS.get_environment("FX_TIME") != ""      # FX_TIME=1: the script's share a picture (middle, longest) and the graphics card's, every 40 pictures
func show_effects(b: PackedByteArray, at: int, n: int, cam: Camera3D) -> void:
	if not TIMING: _take(); _show(b, at, n, cam); return
	_take(); var t0 := Time.get_ticks_usec(); _show(b, at, n, cam); cost.append((Time.get_ticks_usec() - t0) / 1000.0)
	if cost[-1] > SHOW: print("  effects took %.1f ms at call %d, pictures %d" % [cost[-1], cost.size(), pass_.many])
	if cost.size() == 40: cost.sort(); print("effects script ms: middle %.2f, one in twenty over %.2f, longest %.2f; effect pictures now %d; card %.2f ms" % [cost[20], cost[37], cost[39], pass_.many, pass_.card_ms]); cost = []
var LOOSE_UP := false      # blasts of a shot follow the shot like everything else (Sasuke's explosion 2.28 -> 0.46 off, Gintoki's bomb the same)
func _show(b: PackedByteArray, at: int, n: int, cam: Camera3D) -> void:
	var seen := {}
	for i in n:
		var o := at + RECORD * i; var id := b.decode_u32(o); var began := b.decode_u32(o + 4); var time := maxf(b.decode_float(o + 92) - LAG, 0.0) / 30.0
		var name_ := b.slice(o + 16, o + 48).get_string_from_ascii().get_slice("_PS3", 0); var key := "%d %s" % [id, name_]; seen[key] = true
		if not running.has(key): running[key] = {"began": 0, "time": 0.0, "nodes": [], "spot": Node3D.new()}; add_child(running[key].spot)
		var r: Dictionary = running[key]; var f := library(name_)
		if f.is_empty(): continue
		# place: the game's x is the other way round; its direction is the way of the blow (our +Z), roll turns round it
		var d := Vector3(-b.decode_float(o + 80), b.decode_float(o + 84), b.decode_float(o + 88)); d = d.normalized() if d.length() > 0.01 else Vector3.BACK
		var loose := b.decode_u32(o + 8) & 0x100 != 0; var nowhere := d == Vector3.BACK      # loose: hangs on a blast or shot of its own; nowhere: the game gave no direction
		if loose and LOOSE_UP: d = Vector3(d.x, 0, d.z).normalized() if Vector2(d.x, d.z).length() > 0.01 else Vector3.BACK
		var side := Vector3.UP.cross(d); side = side.normalized() if side.length() > 0.01 else Vector3.RIGHT; var size := maxf(b.decode_float(o + 60), 0.001)
		var way := Basis(side, d.cross(side), d); way = Basis(d, -b.decode_float(o + 76)) * way
		r.spot.global_transform = Transform3D(way, Vector3(-b.decode_float(o + 64), b.decode_float(o + 68), b.decode_float(o + 72)))
		var step := clampf(time - r.time, 0.0, 0.5); r.time = time; var ending := b.decode_u32(o + 8) & 2 != 0
		for e in r.nodes:                                  # layer 9 (19) is the end: the endless ones stop
			e.ending = ending or (int(e.layer.endless) != 0 and int(e.layer.number) % 10 != 9 and began & (1 << (int(e.layer.number) / 10 * 10 + 9)) != 0)
			e.owner_man = b.decode_u32(o + 12) - 1
		for l in f.layers:
			var bit := 1 << int(l.number)
			if began & bit == 0 or r.began & bit != 0: continue
			var e: Node3D = Effect.new(); e.effect_name = name_; e.standing = nowhere or loose and LOOSE_UP; r.spot.add_child(e); e.start(l, dir + f.set + "/tex", id + r.nodes.size()); e.scale = Vector3.ONE * size * (float(f.scale) if float(f.scale) > 0.0 and not (loose or nowhere) else 1.0)      # not for what hangs on a shot or on nothing (explosion: 3.0 unused). The file has a scale of its own (Goku's charge 0.8)
			e.point = point; e.owner_man = b.decode_u32(o + 12) - 1; e.tint = Vector3(b.decode_float(o + 48), b.decode_float(o + 52), b.decode_float(o + 56))
			if loose: e.lean = Vector3(0, 0, 0.4)      # Likely: the bits of a blast fly up and a little on along the way it came (Gintoki's bomb, 20 bits)
			r.nodes.append(e)
		r.began |= began
		for e in r.nodes: e.advance(step)
	for k in running.keys(): if not seen.has(k): running[k].spot.queue_free(); running.erase(k)
	draw(cam)

## hands every picture on show to fx_pass.gd, in the game's order: record by record, layer by layer, part by part
var pass_: CompositorEffect
func draw(cam: Camera3D) -> void:
	if pass_ == null:
		pass_ = preload("res://fx_pass.gd").new(); pass_.meshes = Effect.meshes
		var c := cam.compositor if cam.compositor != null else Compositor.new(); c.compositor_effects = c.compositor_effects + [pass_]; cam.compositor = c
	var list_ := []; var turn := 0; var eye := cam.global_position      # one entry for each running part
	for k in running:
		for e in running[k].nodes:
			for q in e.parts:
				if q.pics.is_empty(): continue
				var i: int = e.first(q)
				if i >= 0: list_.append([e.far(q, i, eye), turn + int(q.pics[i + 3]), e, q])
			turn += 1000000
	list_.sort_custom(func(x, y): return x[0] > y[0] or x[0] == y[0] and x[1] < y[1])
	var heads := PackedFloat32Array(); var pics := PackedFloat32Array(); var who := PackedInt32Array(); var runs := []; var n := 0; var r := []; var one := PackedInt32Array()
	for g in list_:
		var q: Effect.Part = g[3]; var many := q.pics.size() / 4
		one.resize(many); one.fill(heads.size() / 32); who.append_array(one); heads.append_array(g[2].head(q)); pics.append_array(q.pics)
		if n > 0 and r[2] == q.tex and r[3] == q.key and r[4] == q.blend and r[5] == q.to: r[1] += many
		else: r = [n, many, q.tex, q.key, q.blend, q.to]; runs.append(r)
		n += many
	pass_.heads = heads.to_byte_array(); pass_.pics = pics.to_byte_array(); pass_.who = who.to_byte_array(); pass_.book = Effect.book; pass_.runs = runs; pass_.many = n; shown = list_
	var v := cam.global_basis; pass_.seen = PackedFloat32Array([eye.x, eye.y, eye.z, 0, v.y.x, v.y.y, v.y.z, 0, v.z.x, v.z.y, v.z.z, 0])

## what is on screen now, for finding out which part makes a wrong picture: FX_LIST=2 prints them in the game's own form (middle, two sides, colour), FX_DUMP=file the bare numbers
var shown := []
func list(_cam: Camera3D) -> void:
	var b: PackedByteArray = pass_.drawn(); var n := 0; if b.is_empty(): return
	if OS.get_environment("FX_DUMP") != "": FileAccess.open(OS.get_environment("FX_DUMP"), FileAccess.WRITE).store_buffer(b)
	var f := b.to_float32_array()
	for g in shown:
		var q: Effect.Part = g[3]
		for i in q.pics.size() / 4:
			var o := n * 24; n += 1; var x := Vector3(f[o], f[o + 1], f[o + 2]); var y := Vector3(f[o + 4], f[o + 5], f[o + 6]); var two := 2.0 if q.flags & 1 else 1.0
			if x == Vector3.ZERO and y == Vector3.ZERO: continue
			print("%-16s L%d part %2d %s tex %d shape %d mid %6.2f %6.2f %6.2f  sides %.2f %.2f  colour (%d, %d, %d, %d)" % [g[2].effect_name, g[2].layer.number, q.order, ["mix", "add", "mix", "sub"][q.blend], q.p.tracks.texture[0].value[0], int(q.p.get("shape", -1)), -f[o + 12], f[o + 13], f[o + 14], x.length() / two, y.length() / two, f[o + 16] * 128, f[o + 17] * 128, f[o + 18] * 128, f[o + 19] * 128])
