extends RefCounted
## The parts of a stage that move by themselves (stage 04's train, the clouds of 03, the stars of 06 ...), from the
## chains and the table "moves" that stage_motion.py writes. A chain goes from the top down: a number = a track of the
## table, 16 numbers = a fixed matrix. All tracks go round, 60 steps a second.

const STEPS := 60.0

var tracks := []   # {frames, translation, rotation, scale}: times and values apart
var parts := []   # [node, chain]
var pictures := []   # [material, its value, length of a round]
var now: Array[Transform3D] = []
var seconds := OS.get_environment("STAGE_SECONDS").to_float()   # how long it has been moving
var stands := seconds > 0.0   # STAGE_SECONDS holds it there, for pictures
var ahead := {}   # length of a round -> how many steps the game's own clock is ahead of `seconds`
var stood := {}   # the same -> where the game's clock stood last
var idle := 0.0   # how long the game's clocks have stood still (the match is paused)
var effects: Node3D   # stage_fx.gd: its smoke rides on the train

func _init(table: Array) -> void:
	for t: Dictionary in table:
		var one := {"frames": float(t["frames"])}
		for kind: String in ["translation", "rotation", "scale"]:
			var times := PackedFloat32Array()
			var values := []
			for k: Array in t[kind]:
				times.append(k[0])
				values.append(Quaternion(k[1], k[2], k[3], k[4]) if kind == "rotation" else Vector3(k[1], k[2], k[3]))
			one[kind] = [times, values]
		tracks.append(one)
	now.resize(tracks.size())
	_step()

## the fixed matrices of a chain as transforms, the numbers as they are
static func read(chain: Array) -> Array:
	return chain.map(func(s): return int(s) if not s is Array else Transform3D(Basis(Vector3(s[0], s[1], s[2]),
			Vector3(s[4], s[5], s[6]), Vector3(s[8], s[9], s[10])), Vector3(s[12], s[13], s[14])))

func add(node: Node3D, chain: Array) -> void:
	parts.append([node, read(chain)])
	node.transform = place(parts[-1][1])

func place(chain: Array) -> Transform3D:
	var t := Transform3D.IDENTITY
	for s in chain:
		t *= now[s] if s is int else s
	return t

## the same after another time than now
func place_at(chain: Array, when: float) -> Transform3D:
	var t := Transform3D.IDENTITY
	for s in chain:
		t *= _track(s, when) if s is int else s
	return t

## the game's own clocks (live_link.h): length of a round and the step it is at, for each of the stage's motions
func set_clocks(b: PackedByteArray, at: int) -> void:
	for k in 6:
		var length := b.decode_float(at + 8 * k)
		if length < 1.0 or stands:
			return
		var step := b.decode_float(at + 8 * k + 4)
		var off := fposmod(step - seconds * STEPS - ahead.get(length, 0.0) + length / 2, length) - length / 2
		# a little off = between two pictures of the game: only drawn nearer, or everything would tremble
		ahead[length] = ahead.get(length, 0.0) + (off if not ahead.has(length) or absf(off) > 8.0 else 0.1 * off)
		if stood.get(length, -1.0) != step:
			idle = 0.0
		stood[length] = step

## pictures that wander over their surface: their shaders have a value step_N for a round of N steps
func add_picture(m: ShaderMaterial) -> void:
	if not "uniform float step_" in m.shader.code:
		return
	for u: Dictionary in m.shader.get_shader_uniform_list():
		if u["name"].begins_with("step_"):
			pictures.append([m, StringName(u["name"]), u["name"].trim_prefix("step_").to_float()])

func move(delta: float) -> void:
	idle += delta
	if not stands and (ahead.is_empty() or idle < 0.1):
		seconds += delta
	_step()
	for p: Array in parts:
		p[0].transform = place(p[1])
	for p: Array in pictures:
		p[0].set_shader_parameter(p[1], step_of(p[2], seconds))
	if effects != null:
		effects.ride(seconds)

func _step() -> void:
	for i in tracks.size():
		now[i] = _track(i, seconds)

## the step a round of this length is at
func step_of(length: float, when: float) -> float:
	var first := 0.0
	if ahead.has(length):
		first = ahead[length]
	else:
		for l: float in ahead:   # no clock of its own: one that goes round in a multiple of it
			first = ahead[l]   # or any, they all start with the match
			if is_zero_approx(fmod(l, length)):
				break
	return fposmod(when * STEPS + first, length)

func _track(i: int, when: float) -> Transform3D:
	var t: Dictionary = tracks[i]
	var f := step_of(t["frames"], when)
	var turn: Quaternion = _at(t["rotation"], f)
	return Transform3D(Basis(turn.normalized()) * Basis.from_scale(_at(t["scale"], f)), _at(t["translation"], f))

func _at(keys: Array, f: float) -> Variant:
	var times: PackedFloat32Array = keys[0]
	var values: Array = keys[1]
	var k := times.bsearch(f, false)   # the first key after f
	if k == 0:
		return values[0]
	if k == times.size():
		return values[-1]
	var share := (f - times[k - 1]) / (times[k] - times[k - 1])
	var a: Variant = values[k - 1]
	var b: Variant = values[k]
	if a is Quaternion and a.dot(b) < 0.0:
		b = -b
	return a + (b - a) * share
