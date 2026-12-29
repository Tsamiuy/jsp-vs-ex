extends RefCounted
## The lights of attacks on the pieces of a stage. A piece whose program has places for point lights ("light_slots" in
## scene.json) gets the lights the game would give it, the same choice as pick() in lamps.gd. The lights stand in one
## small table that all the stage's materials read, a piece only has the numbers of its columns: a light that moves
## costs one new table, a piece is told only when its choice changes. Nothing is done while no such light is on.
## When the running game tells its own search for lights (search in lamps.gd), the pieces get what that search finds.
const Lamps := preload("res://lamps.gd")
const CELL := 16.0
const MARGIN := 4.0   # how far a light moves until the pieces around it are looked up again
# columns of the table: 0 not used, then the attacks' lights, the stage's own, those of the game's search, the last = no
# light
const OWN := 1 + Lamps.MOST
const NONE := 31
var own: Array[Dictionary] = []   # the stage's own lamps, in the form of lamps.gd; "flicker": [times, strengths]
var flickering := PackedInt32Array()
var told := false   # with more than two of its own the materials cannot know which: every piece is told once
var pieces: Array[MeshInstance3D] = []
var slots := PackedInt32Array()
var boxes: Array[AABB] = []
var cells := {}   # Vector2i -> numbers of the pieces that touch this square of the ground
var around := []   # per light in the list: [place and reach at the last look-up, the pieces about there]
var by_own := []   # per piece: the stage's own lamps that reach it, best first
var lit := {}   # number of a piece -> its two columns
var turn := 0
var heard := 0
# per piece: 1 = its places always go to the stage's own lamps, unless the search says else
var full := PackedByteArray()
# for the game's search
var touched := PackedInt64Array()   # per piece: bit i = reach i touches it
var reaches := []   # [place at the last look-up, reach, the pieces near its edge there, place]
var given := []   # per reach: the column and the priority of its light
var known := []   # per number of places: the bits of a piece -> its columns, null = as without attacks
var close := {}   # pieces between two lights of the same priority: the nearer one can change
var image := Image.create_empty(NONE + 1, 3, false, Image.FORMAT_RGBAF)
var table: ImageTexture

func _init(lamps: Array) -> void:
	turn = Lamps.turn
	Lamps.placed = lamps.is_empty()
	for l: Dictionary in lamps:
		var c: Array = l.color
		var f: Array = l.falloff
		own.append({"at": Vector3(l.at[0], l.at[1], l.at[2]), "range": float(l.range), "color": Vector4(c[0], c[1], c[2],
				1.0), "falloff": Vector4(f[0], f[1], f[2], f[3]), "priority": int(l.priority)})
		if l.has("flicker"):
			own[-1].flicker = l.flicker
			own[-1].full = own[-1].color
			flickering.append(own.size() - 1)
	told = own.size() <= 2
	for k in own.size():
		write(OWN + k, own[k])
	write(NONE, Lamps.NONE)
	table = ImageTexture.create_from_image(image)

func write(column: int, l: Dictionary) -> void:
	image.set_pixel(column, 0, Color(l.color.x, l.color.y, l.color.z, l.range))
	image.set_pixel(column, 1, Color(l.falloff.x, l.falloff.y, l.falloff.z, l.falloff.w))
	image.set_pixel(column, 2, Color(l.at.x, l.at.y, l.at.z, 1.0))

## box: middle and half size of the piece, as the game has them in the stage's file (a bit larger than the piece)
func add(mi: MeshInstance3D, places: int, box: Array) -> void:
	pieces.append(mi)
	slots.append(places)
	var half := Vector3(box[3], box[4], box[5])
	boxes.append(AABB(Vector3(box[0], box[1], box[2]) - half, half * 2.0))

func square(x: float, z: float) -> Vector2i:
	return Vector2i(floori(x / CELL), floori(z / CELL))

func touches(l: Dictionary, box: AABB) -> bool:
	var at: Vector3 = l.at
	return at.distance_squared_to(at.clamp(box.position, box.end)) < l.range * l.range

## once, when all pieces stand in their places; they do not move
func sort_pieces() -> void:
	for n in pieces.size():
		var box := pieces[n].global_transform * boxes[n]
		boxes[n] = box
		var mine := range(own.size()).filter(func(k: int) -> bool: return touches(own[k], box))
		mine.sort_custom(func(i: int, k: int) -> bool: return better(own[i], own[k], box.get_center()))
		by_own.append(mine)
		full.append(int(mine.size() >= slots[n] and own[mine[slots[n] - 1]].priority > Lamps.EFFECT))
		var a := square(box.position.x, box.position.z)
		var b := square(box.end.x, box.end.z)
		for x in range(a.x, b.x + 1):
			for z in range(a.y, b.y + 1):
				cells.get_or_add(Vector2i(x, z), []).append(n)

func better(a: Dictionary, b: Dictionary, middle: Vector3) -> bool:
	if a.priority != b.priority:
		return a.priority > b.priority
	return middle.distance_squared_to(a.at) < middle.distance_squared_to(b.at)

## once a picture, after the list in lamps.gd is filled
func update() -> void:
	if not told:
		told = true
		for n in pieces.size():
			show_on(n, choose(n, []))
	if not Lamps.search.is_empty():
		by_search()
		return
	if not touched.is_empty():
		forget_search()
	if turn == Lamps.turn and heard == Lamps.heard:
		if not flickering.is_empty():
			flicker()
			table.update(image)
		return
	if not flickering.is_empty():
		flicker()
	turn = Lamps.turn
	heard = Lamps.heard
	var near := {}   # the pieces the attacks' lights reach -> the numbers of these lights
	for k in Lamps.now.size():
		var l := Lamps.now[k]
		write(1 + k, l)
		var at: Vector3 = l.at
		var reach: float = l.range * l.range
		for n in candidates(k, at, l.range):
			if full[n]:
				continue
			var box := boxes[n]
			if at.distance_squared_to(at.clamp(box.position, box.end)) < reach:
				if near.has(n):
					near[n].append(k)
				else:
					near[n] = [k]
	if not Lamps.now.is_empty() or not flickering.is_empty():
		table.update(image)
	for n: int in lit.keys():
		if not near.has(n):
			show_on(n, choose(n, []))
	for n: int in near:
		show_on(n, choose(n, near[n]))

## The same with the game's search: a piece goes through the reaches in their order, takes the light of each one that
## touches it, also a second time, and stops with four. Then the higher priority and the nearer one go first.
## Only what changed since the last step is done again: most pieces lie well inside or outside of a reach.
func by_search() -> void:
	if not flickering.is_empty():
		flicker()
	if heard == Lamps.heard:
		if not flickering.is_empty():
			table.update(image)
		return
	turn = Lamps.turn
	heard = Lamps.heard
	if touched.is_empty():
		touched.resize(pieces.size())
	var columns := []   # of the attacks' lights: [light, column]
	var gives := []   # per reach: the column and the priority of its light
	var changed := {}
	for i in Lamps.search.size():
		var reach: Array = Lamps.search[i]
		gives.append([column_of(reach[2], columns), reach[2].priority])
		touch(i, reach[0], reach[1], changed)
	for i in range(Lamps.search.size(), reaches.size()):
		touch(i, Vector3.ZERO, -MARGIN * 2.0, changed)   # this one is gone
	table.update(image)
	if gives != given:
		given = gives
		known = [{}, {}, {}]
		for n in pieces.size():
			show_on(n, found(n))
		return
	for n: int in changed:
		show_on(n, found(n))
	for n: int in close.keys():
		if not changed.has(n):
			show_on(n, found(n))

func forget_search() -> void:
	touched.clear()
	reaches.clear()
	given.clear()
	close.clear()

## the stage's own lamps are known by their place and keep their columns and their flicker
func column_of(l: Dictionary, columns: Array) -> int:
	for k in own.size():
		if own[k].priority == l.priority and own[k].at.distance_squared_to(l.at) < 0.01:
			return OWN + k
	for c: Array in columns:
		if is_same(c[0], l):
			return c[1]
	var column := OWN + own.size() + columns.size()
	if column >= NONE:
		return NONE
	write(column, l)
	columns.append([l, column])
	return column

func touch(i: int, at: Vector3, reach: float, changed: Dictionary) -> void:
	if i == reaches.size():
		reaches.append([at, -1.0, PackedInt32Array(), at])
	var last: Array = reaches[i]
	var bit := 1 << i
	if last[1] == reach and at.distance_squared_to(last[0]) < MARGIN * MARGIN:
		if last[3] == at:
			return
		last[3] = at
		for n: int in last[2]:
			var box := boxes[n]
			if (at.distance_to(at.clamp(box.position, box.end)) < reach) != (touched[n] & bit != 0):
				touched[n] ^= bit
				changed[n] = true
		return
	var edge := PackedInt32Array()
	for n in boxes.size():
		var box := boxes[n]
		var far := at.distance_to(at.clamp(box.position, box.end))
		if (far < reach) != (touched[n] & bit != 0):
			touched[n] ^= bit
			changed[n] = true
		if absf(far - reach) <= MARGIN:
			edge.append(n)
	reaches[i] = [at, reach, edge, at]

func found(n: int) -> Vector2i:
	var bits := touched[n]
	close.erase(n)
	if known[slots[n]].has(bits):
		var picks = known[slots[n]][bits]
		return choose(n, []) if picks == null else picks
	var list := []   # [column, priority, number of the reach]
	var same := false
	for i in given.size():
		if bits & (1 << i) and list.size() < 4:
			for e: Array in list:
				same = same or (e[1] == given[i][1] and e[0] != given[i][0])
			list.append([given[i][0], given[i][1], i])
	var middle := boxes[n].get_center()
	list.sort_custom(func(a: Array, b: Array) -> bool: return (a[1] > b[1] if a[1] != b[1]
			else middle.distance_squared_to(Lamps.search[a[2]][2].from)
			< middle.distance_squared_to(Lamps.search[b[2]][2].from)))
	var out := Vector2i(NONE, NONE)
	for place in mini(slots[n], list.size()):
		out[place] = list[place][0]
	# with no more than two of its own the material has them itself
	var others := list.is_empty() or (own.size() <= 2 and list.size() >= slots[n]
			and range(slots[n]).all(func(p: int) -> bool: return is_own(out[p])))
	if same:
		close[n] = true
	else:
		known[slots[n]][bits] = null if others else out
	return choose(n, []) if others else out

func is_own(column: int) -> bool:
	return column >= OWN and column < OWN + own.size()

## the strength of the lamps over fires, from the key lists of the game's files, 30 steps a second
func flicker() -> void:
	for k in flickering:
		var times: Array = own[k].flicker[0]
		var values: Array = own[k].flicker[1]
		var t := fmod(Time.get_ticks_msec() * 0.03, float(times[-1]))
		var i := maxi(times.bsearch(t, false), 1)
		var c: Vector4 = own[k].full * lerpf(values[i - 1], values[i], inverse_lerp(times[i - 1], times[i], t))
		own[k].color = c
		write(OWN + k, own[k])

func candidates(k: int, at: Vector3, reach: float) -> PackedInt32Array:
	if around.size() <= k:
		around.resize(k + 1)
	var last = around[k]
	if last != null and last[1] == reach and at.distance_squared_to(last[0]) < MARGIN * MARGIN:
		return last[2]
	var wide := {"at": at, "range": reach + MARGIN}
	var a := square(at.x - wide.range, at.z - wide.range)
	var b := square(at.x + wide.range, at.z + wide.range)
	var found := {}
	for x in range(a.x, b.x + 1):
		for z in range(a.y, b.y + 1):
			for n: int in cells.get(Vector2i(x, z), []):
				if not found.has(n) and touches(wide, boxes[n]):
					found[n] = true
	around[k] = [at, reach, PackedInt32Array(found.keys())]
	return around[k][2]

func choose(n: int, order: Array) -> Vector2i:
	if order.size() == 1 and by_own[n].is_empty():
		return Vector2i(1 + order[0], NONE)
	var middle := boxes[n].get_center()
	if order.size() > 1:
		order.sort_custom(func(i: int, k: int) -> bool: return better(Lamps.now[i], Lamps.now[k], middle))
	var mine: Array = by_own[n]
	var out := Vector2i(NONE, NONE)
	var i := 0
	var k := 0
	for place in slots[n]:
		if i < order.size() and (k >= mine.size() or better(Lamps.now[order[i]], own[mine[k]], middle)):
			out[place] = 1 + order[i]
			i += 1
		elif k < mine.size():
			out[place] = OWN + mine[k]
			k += 1
	# all places are the stage's own lamps', which the material has itself if there are no more than two
	return Vector2i.ZERO if i == 0 and (own.size() <= 2 or mine.is_empty()) else out

func show_on(n: int, picks: Vector2i) -> void:
	if lit.get(n, Vector2i.ZERO) == picks:
		return
	pieces[n].set_instance_shader_parameter("light_pick", picks)
	if picks == Vector2i.ZERO:
		lit.erase(n)
	else:
		lit[n] = picks
