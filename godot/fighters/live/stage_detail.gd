extends Node
## The game's simpler models for far objects (its LOD object, func_003959C8). Every placed object has up to three
## models. Which one is shown depends on how far the object's own origin is from the camera; some objects are gone
## beyond a distance.
## Numbers from scene.json: "distances" (at, near, middle, gone) and per instance "levels" [number, 1 near + 2 middle +
## 4 far].
## An object takes a farther level (or goes) only this much beyond the game's limit, and comes back at the limit itself.
## Without it a camera that swings a few centimetres around a limit switches the object on and off.
const MARGIN := 1.02
var spots := PackedVector3Array()
var limits := PackedVector3Array()   # squared: near up to, middle up to, gone beyond (0 = never)
var shown := PackedInt32Array()
var parts := []   # per object: mask -> the node that holds its models of these levels
var last_eye := Vector3.INF
var last_near := false
var last_other := Vector3.INF
var other: Camera3D   # a second camera that sees the scene too (split screen): the nearer of the two counts
var near_only := false   # the near model everywhere (MODEL_DETAIL=0)

## by, gone_by: how many times the game's distances (MODEL_DETAIL and OBJECT_DISTANCE in stage_view.gd)
func _init(distances: Array = [], by := 1.0, gone_by := 1.0) -> void:
	near_only = by <= 0.0
	process_priority = 101   # after both cameras of a split screen have moved (run_live.gd, 100)
	for d in distances:
		spots.append(Vector3(d["at"][0], d["at"][1], d["at"][2]))
		limits.append(Vector3(pow(d["near"] * by, 2), pow(d["middle"] * by, 2), pow(d["gone"] * gone_by, 2)))
		shown.append(-1)
		parts.append({})

## The parent for a model: shown and hidden here by distance. The model's own `visible` stays free for what broke or
## came off.
func place(level: Array, root: Node3D) -> Node3D:
	if int(level[0]) < 0:
		return root
	var held: Dictionary = parts[int(level[0])]
	if not held.has(int(level[1])):
		var holder := Node3D.new()
		holder.visible = false
		root.add_child(holder)
		held[int(level[1])] = holder
		shown[int(level[0])] = -1
		last_eye = Vector3.INF
	return held[int(level[1])]

func _process(_delta: float) -> void:
	var cam := get_viewport().get_camera_3d()
	if cam == null:
		return
	var eye := cam.global_position
	var eye_2 := other.global_position if is_instance_valid(other) else eye
	if eye == last_eye and eye_2 == last_other and near_only == last_near:
		return
	last_eye = eye
	last_other = eye_2
	last_near = near_only
	for i in spots.size():
		var d := spots[i].distance_squared_to(eye)
		if eye_2 != eye:
			d = minf(d, spots[i].distance_squared_to(eye_2))
		var m := limits[i]
		var now := level(d, m)
		if shown[i] > 0 and (now == 0 or now > shown[i]):
			now = level(d, m * MARGIN * MARGIN)
		if now != shown[i]:
			shown[i] = now
			for mask: int in parts[i]:
				parts[i][mask].visible = (mask & now) != 0

## 1 near, 2 middle, 4 far, 0 gone. d and the limits are squared distances.
func level(d: float, m: Vector3) -> int:
	return 0 if m.z > 0.0 and d > m.z else 1 if near_only or d <= m.x else 2 if d <= m.y else 4
