extends Node
## The game's simpler models for far objects (its LOD object, func_003959C8). Every placed object has up to three models. Which one
## is shown depends on how far the object's own origin is from the camera; some objects are gone beyond a distance.
## Numbers from scene.json: "distances" (at, near, middle, gone) and per instance "levels" [number, 1 near + 2 middle + 4 far].
var spots := PackedVector3Array()
var limits := PackedVector3Array()   # squared: near up to, middle up to, gone beyond (0 = never)
var shown := PackedInt32Array()
var parts := []                      # per object: mask -> the node that holds its models of these levels
var near_only := false               # the near model everywhere (MODEL_DETAIL=0, or to compare)

func _init(distances: Array = [], by := 1.0, gone_by := 1.0) -> void:
	near_only = by <= 0.0
	for d in distances:
		spots.append(Vector3(d["at"][0], d["at"][1], d["at"][2]))
		limits.append(Vector3(pow(d["near"] * by, 2), pow(d["middle"] * by, 2), pow(d["gone"] * gone_by, 2)))
		shown.append(-1)
		parts.append({})

## The parent for a model: shown and hidden here by distance. The model's own `visible` stays free for what broke or came off.
func place(level: Array, root: Node3D) -> Node3D:
	if int(level[0]) < 0:
		return root
	var held: Dictionary = parts[int(level[0])]
	if not held.has(int(level[1])):
		var holder := Node3D.new()
		holder.visible = false
		root.add_child(holder)
		held[int(level[1])] = holder
	return held[int(level[1])]

func _process(_delta: float) -> void:
	var cam := get_viewport().get_camera_3d()
	if cam == null:
		return
	var eye := cam.global_position
	for i in spots.size():
		var d := spots[i].distance_squared_to(eye)
		var m := limits[i]
		var now := 0 if m.z > 0.0 and d > m.z else 1 if near_only or d <= m.x else 2 if d <= m.y else 4
		if now != shown[i]:
			shown[i] = now
			for mask: int in parts[i]:
				parts[i][mask].visible = (mask & now) != 0
