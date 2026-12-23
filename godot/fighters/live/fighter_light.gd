extends Node
# The weak warm light every fighter of the game carries: it is fixed to the bone FACE and turned 50 degrees to the side
# (the game's func_00026C18 and func_00309160). Colour and strength are in the fighter's shaders, this keeps its direction.
const LOCAL := Vector3(0.766044, 0.0, -0.642788)
var skel: Skeleton3D
var bone := -1
var parts: Array[GeometryInstance3D] = []
var last := Vector3.ZERO

static func follow(fighter: Node3D) -> void:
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
		return

func _process(_dt: float) -> void:
	var d := ((skel.global_transform * skel.get_bone_global_pose(bone)).basis * LOCAL).normalized()
	if d.dot(last) > 0.9995:   # less than 2 degrees: nothing to send
		return
	last = d
	for m in parts:
		m.set_instance_shader_parameter("fill_dir", d)
