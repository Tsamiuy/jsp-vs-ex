extends Node
# The weak warm light every fighter of the game carries: it is fixed to the bone FACE and turned 50 degrees to the side
# (the game's func_00026C18 and func_00309160). This keeps its direction. Attacks give it another colour, strength and
# angles for a while (Goku's beam: blue, 70 times as strong): set_own(), from the block of live_link.h.
# One lamp lights him besides: his shaders read a single lamp slot. It goes to the best of the lights of attacks
# (lamps.gd), the lamps among a stage's placed effects (stage 08) and the stage's own lamp; with none of the first two
# in reach the slot holds what the stage gave it. Nothing is done while there is no such light.
const Lamps := preload("res://lamps.gd")
const LOCAL := Vector3(0.766044, 0.0, -0.642788)
const COLOR := Vector3(0.057, 0.0475, 0.0365)
var skel: Skeleton3D
var bone := -1
var parts: Array[GeometryInstance3D] = []
var last := Vector3.ZERO
var way := LOCAL
var color := COLOR
var lit := false   # a lamp shines on him that is not the stage's own
var mats: Array[ShaderMaterial] = []
var own := {}   # the stage's own lamp as his materials got it
var seen_turn := 0
var angles := Vector2.INF
var sent_angles := Vector2.INF
var sent_color := Vector3.INF
var refresh := true
var next_lamp := 0
var lamp_at := Vector3.INF
var flickers := false
var last_basis := Basis.IDENTITY
static var lamps: Array = []   # of the stage on show, see effect_lights() in look_params.py

## Call it once per fighter; null = the model has no such bone.
static func follow(fighter: Node3D) -> Node:
	for s: Skeleton3D in fighter.find_children("*", "Skeleton3D", true, false):
		var b := s.find_bone("FACE")
		if b < 0:
			continue
		var n := new()
		n.skel = s
		n.bone = b
		for m in fighter.find_children("*", "MeshInstance3D", true, false):
			n.parts.append(m)
		fighter.add_child(n)
		fighter.visibility_changed.connect(n._visibility)
		n._visibility()
		return n
	return null

## The light as the game has it now: its colour times its strength, and its two angles in radians (to the side, up)
func set_own(c: Vector3, side: float, up: float) -> void:
	color = c
	angles = Vector2(side, up)

# The fighter is shown before its new pose is set. Read the pose just before drawing.
func _visibility() -> void:
	refresh = true
	if (get_parent() as Node3D).is_visible_in_tree():
		if not RenderingServer.frame_pre_draw.is_connected(_light):
			RenderingServer.frame_pre_draw.connect(_light)
	elif RenderingServer.frame_pre_draw.is_connected(_light):
		RenderingServer.frame_pre_draw.disconnect(_light)

func _light() -> void:
	if not is_inside_tree() or not can_process():
		return
	var changed := angles != sent_angles
	if changed:
		sent_angles = angles
		way = Vector3(cos(angles.y) * sin(angles.x), sin(angles.y), -cos(angles.y) * cos(angles.x))
	var at := skel.global_transform * skel.get_bone_global_pose(bone)
	if not lamps.is_empty() or lit or not Lamps.now.is_empty():
		var other := seen_turn != Lamps.turn
		if refresh or other or ((flickers or at.origin != lamp_at) and (not Lamps.now.is_empty()
				or Time.get_ticks_msec() >= next_lamp)):
			seen_turn = Lamps.turn
			lamp_at = at.origin
			lamp_light(at.origin)
	var paint := refresh or not color.is_equal_approx(sent_color)
	if not refresh and not changed and not paint and at.basis == last_basis:
		return
	last_basis = at.basis
	var d := (at.basis * way).normalized()
	var turn := refresh or d.dot(last) <= 0.9995
	refresh = false
	if not turn and not paint:
		return
	if turn:
		last = d
	if paint:
		sent_color = color
	for m in parts:
		if turn:
			m.set_instance_shader_parameter("fill_dir", d)
		if paint:
			m.set_instance_shader_parameter("fill_color", color)

## face = where his head is. The box the game takes is one for each mesh; here one round the whole fighter.
func lamp_light(face: Vector3) -> void:
	if mats.is_empty():
		_read_own()
	var box := AABB(face, Vector3.ZERO)
	var foot := (get_parent() as Node3D).global_position
	if foot.distance_to(face) < 3.0:   # in scenes the bones can be far from the place he stands at
		box = box.expand(foot)
	box = box.grow(0.3)
	var others: Array[Dictionary] = []
	for l: Dictionary in lamps:
		others.append({"at": Vector3(l["at"][0], l["at"][1], l["at"][2]), "range": l["range"],
				"priority": Lamps.EFFECT, "placed": l})
	if not own.is_empty():
		others.append(own)
	var best := Lamps.pick(box, 1, others)
	var one: Dictionary = best[0] if not best.is_empty() else {}
	var placed: Dictionary = one.get("placed", {})
	next_lamp = Time.get_ticks_msec() + ceili(float(placed.get("every", 0.1)) * 1000.0)
	flickers = not placed.is_empty() and placed["flicker"] != 0.0
	if one.is_empty() or one == own:
		if lit:
			lit = false
			_fill(own if not own.is_empty() else Lamps.NONE)
		return
	lit = true
	if not placed.is_empty():
		var c: Array = placed["color"]
		var s: float = placed["strength"] + placed["flicker"] * randf()
		one.color = Vector4(c[0] * s, c[1] * s, c[2] * s, 1.0)
		one.falloff = Vector4(0.1, 0.0, 0.001, placed["power"])
	_fill(one)

func _fill(l: Dictionary) -> void:
	for sm in mats:
		sm.set_shader_parameter("st_point0_color", l.color)
		sm.set_shader_parameter("st_point0_at", l.at)
		sm.set_shader_parameter("st_point0_falloff", l.falloff)
		sm.set_shader_parameter("st_point0_range", l.range)

func _read_own() -> void:
	for m in parts:
		var mesh := (m as MeshInstance3D).mesh
		for k in mesh.get_surface_count() if mesh else 0:
			var sm := mesh.surface_get_material(k) as ShaderMaterial
			if sm != null and not mats.has(sm):
				mats.append(sm)
	for sm in mats:
		var c = sm.get_shader_parameter("st_point0_color")
		if c is Vector4 and Vector3(c.x, c.y, c.z) != Vector3.ZERO:
			own = {"color": c, "at": sm.get_shader_parameter("st_point0_at"),
					"falloff": sm.get_shader_parameter("st_point0_falloff"),
					"range": sm.get_shader_parameter("st_point0_range"), "priority": Lamps.stage_priority}
			return
