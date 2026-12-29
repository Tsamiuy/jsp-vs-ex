extends RefCounted
## The point lights of attacks (effect parts of kind 0x800), for the stage and the fighters.
## live_fx.gd fills the list once a picture; it is empty while no such light is on. One light:
##   at        its place (Vector3)
##   range     its reach: what lies further away gets nothing
##   color     Vector4, colour times strength
##   falloff   Vector4, as the game's POINTLIGHTnATTENUATION
##   priority  higher goes first
static var now: Array[Dictionary] = []
static var turn := 0   # another number whenever the list is or was not empty, so nothing has to be done while it stays

const EFFECT := 20   # the priority of an effect's lights
const MOST := 4   # the game has places for four at once: the highest priorities, the choice for an object comes after
## do the effects a stage has standing in it give light? Not where it has lamps of its own (stage 06)
static var placed := true
static var stage_priority := 256   # of the lamps a stage has itself: 256 on stage 11, 0 on stage 06, no other has one

## what the game puts into a light slot that stays empty
const NONE := {"at": Vector3.ZERO, "range": 1.0, "color": Vector4.ZERO, "falloff": Vector4(1.0, 0.0, 0.001, 0.1)}

## The game's own search, when the block of the running game tells it (live_link.h, light_count): every reach in the
## order the game goes through them, [place, reach, the light an object in reach gets]. That can be another light than
## the one whose reach it is, and the same light can come more than once. A light has "from" besides, the place its
## nearness is measured from. Empty while no attack gives light.
static var search: Array = []
static var heard := 0   # another number whenever something in it changed
const LIST := 166336
const LIGHTS := 24
const REACHES := 32
static var _raw := PackedByteArray()

static func hear(b: PackedByteArray) -> void:
	if now.is_empty() or b.size() < LIST + 16 + LIGHTS * 80 + REACHES * 32 or b.decode_s32(LIST) <= 0:
		if not search.is_empty():
			search = []
			_raw = PackedByteArray()
			heard += 1
		return
	var raw := b.slice(LIST, LIST + 16 + LIGHTS * 80 + REACHES * 32)
	if raw == _raw:
		return
	_raw = raw
	heard += 1
	var lights: Array[Dictionary] = []
	for i in mini(raw.decode_s32(0), LIGHTS):
		var o := 16 + 80 * i
		if raw.decode_s32(o + 68) == 0:
			lights.append({})
			continue
		lights.append({"at": _place(raw, o), "range": raw.decode_float(o + 12), "color": _four(raw, o + 16),
				"falloff": _four(raw, o + 32), "from": _place(raw, o + 48), "priority": raw.decode_s32(o + 60)})
	search = []
	for i in mini(raw.decode_s32(4), REACHES):
		var o := 16 + 80 * LIGHTS + 32 * i
		var gives := raw.decode_s32(o + 20)
		if gives >= 0 and gives < lights.size() and not lights[gives].is_empty():
			search.append([_place(raw, o), raw.decode_float(o + 12), lights[gives]])

static func _place(b: PackedByteArray, o: int) -> Vector3:   # the game's x runs the other way
	return Vector3(-b.decode_float(o), b.decode_float(o + 4), b.decode_float(o + 8))

static func _four(b: PackedByteArray, o: int) -> Vector4:
	return Vector4(b.decode_float(o), b.decode_float(o + 4), b.decode_float(o + 8), b.decode_float(o + 12))

static func set_all(list: Array[Dictionary]) -> void:
	if list.is_empty() and now.is_empty():
		return
	now = list
	turn += 1

## The lights the game gives an object, best first: those whose reach touches the box around it; the higher priority
## goes first, then the one nearer to the middle of the box. more = others to choose from (a stage's own lamps)
static func pick(box: AABB, most: int, more: Array[Dictionary] = []) -> Array[Dictionary]:
	var out: Array[Dictionary] = []
	var middle := box.get_center()
	for l: Dictionary in now + more:
		var p: Vector3 = l.at
		if p.distance_squared_to(p.clamp(box.position, box.end)) < l.range * l.range:
			out.append(l)
	out.sort_custom(func(a, b):
		if a.priority != b.priority:
			return a.priority > b.priority
		return middle.distance_squared_to(a.at) < middle.distance_squared_to(b.at))
	return out.slice(0, most)
