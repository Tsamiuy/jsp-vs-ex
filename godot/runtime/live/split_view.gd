## Split screen (2 Players): two pictures of the one scene, each with its own camera, in the places where the game has
## them. Under the game's bars and texts, over nothing else: the window's own 3D picture is off meanwhile.
extends Control

const AT := 155808   # ll_full.view_count in extension/glue/live_link.h, then 16 bytes further the views, 112 each
const VIEWS := AT + 16
const ONE := 112
const BLURS := VIEWS + 2 * ONE   # each view's zoom blur: strength, from, over, 0
const Zoom := preload("res://zoom_blur.gd")
# layers that only one half shows, the left one's here and the right one's one bit further: its water sheet, what is
# left of a fighter there (SCREEN_LEFT and LEFT in live_play.gd)
const SHEET := 1 << 10
const SCREEN_PART := 1 << 12
const PART := 1 << 14
const SIDES := 3 * (SHEET | SCREEN_PART | PART)

var pictures: Array[SubViewport] = []
var places: Array[TextureRect] = []
var cameras: Array[Camera3D] = []   # left, right
var live: Node3D   # the scene it shows (live_play.gd); it belongs to this one alone, a new scene needs a new one
## as stage_view.gd has them for the whole picture: the light picture, its glow. No sun rays: the game leaves them out
## as soon as it draws more than one view
var lights: Array[Camera3D] = []
var glows: Array[Dictionary] = []
var blurs: Array[ColorRect] = []
var tints: Array[ColorRect] = []   # the colour over a half whose camera is below the water
var fades: Array[ColorRect] = []
var post := false   # each half runs through the passes of the Remaster look
var boxes: Array[Rect2] = []
var left_box := Rect2(0.0, 0.1764, 0.5, 0.5)   # the left half's place in the game's picture
## the water of both halves: its pictures (the scene without it, the scene from below it) belong to one camera, so each
## half has its own two, and a sheet that only it sees
var unders: Array[Camera3D] = []
var mirrors: Array[Camera3D] = []
var sheets: Array[MeshInstance3D] = []
var after: Callable   # called on every pass once everything else has moved
var shape := Vector2(16, 9)   # of the game's picture, which lies in the middle of the window

## the sheets lie in the scene, which may stay when this one goes: their pictures go with it
func _exit_tree() -> void:
	for s in sheets:
		if is_instance_valid(s):
			s.visible = false
			s.queue_free()
	sheets.clear()

func _process(_delta: float) -> void:
	if after.is_valid():
		after.call()

## the game's picture in the window
func shown_at() -> Rect2:
	var wide := shape * minf(size.x / shape.x, size.y / shape.y)
	return Rect2((size - wide) / 2.0, wide)

## true = the game shows two pictures now and the block has both cameras
static func is_split(b: PackedByteArray) -> bool:
	return b.size() >= VIEWS + 2 * ONE and b.decode_s32(AT) == 2

func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	visible = false
	post = live.picture != null
	for i in 2:
		var p: SubViewport
		var t: TextureRect
		if post:
			t = live.remaster.picture(self, true)
			p = t.scene
			boxes.append(Rect2())
		else:
			p = SubViewport.new()
			p.render_target_update_mode = SubViewport.UPDATE_DISABLED
			add_child(p)
			t = TextureRect.new()
			t.mouse_filter = Control.MOUSE_FILTER_IGNORE
			t.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
			add_child(t)
			t.texture = p.get_texture()
		var c := Camera3D.new()
		p.add_child(c)
		c.current = true
		cameras.append(c)
		pictures.append(p)
		places.append(t)
	for i in 2:
		var b := ColorRect.new()
		b.material = Zoom.material()
		blurs.append(b)
		tints.append(ColorRect.new())
		fades.append(ColorRect.new())
	for n: Control in blurs + tints + fades:   # over both pictures and their glow
		n.mouse_filter = Control.MOUSE_FILTER_IGNORE
		n.visible = false
		if post and n in blurs:
			pictures[blurs.find(n)].add_child(n)
		else:
			add_child(n)
	if post:
		resized.connect(_fit_views)

# A resize can arrive between game pictures.
func _fit_views() -> void:
	var all := shown_at()
	if all.size.x < 2.0 or all.size.y < 2.0:
		return
	for i in 2:
		places[i].position = all.position + boxes[i].position * all.size
		places[i].size = boxes[i].size * all.size
		var wanted := Vector2i(places[i].size.round()).max(Vector2i(2, 2))
		pictures[i].size = wanted
		if not glows.is_empty():
			glows[i].pane.size = wanted
		blurs[i].size = wanted
		blurs[i].material.set_shader_parameter("aspect", float(wanted.x) / wanted.y)
		for n in [tints[i], fades[i]]:
			n.position = places[i].position
			n.size = places[i].size

## the glow of both halves; its pictures keep the size of the first time, as those of the whole picture do
func _make_glows() -> void:
	for i in 2:
		var wanted := Vector2i(places[i].size / 4.0).max(Vector2i(2, 2))
		var home: Node = pictures[i] if post else self
		var c: Camera3D = live.small_picture(
				live.light.cull_mask & ~SIDES & ~(live.WATER if live.water != null else 0) | (SHEET | PART) << i, wanted, home)
		var g: Dictionary = live.make_glow(c.get_parent(), live.bloom_info, home)
		lights.append(c)
		glows.append(g)
		home.add_child(g.pane)
		home.move_child(g.pane, blurs[i if post else 0].get_index())

func _make_water() -> void:
	var by: float = get_viewport().get_visible_rect().size.y / live.under.get_parent().size.y
	for i in 2:
		var wanted := Vector2i(places[i].size / by).max(Vector2i(2, 2))
		var home: Node = pictures[i] if post else self   # inside the half: drawn before it
		unders.append(live.small_picture(live.under.cull_mask | PART << i, wanted, home))
		mirrors.append(live.small_picture(live.mirror.cull_mask, wanted, home))
		var m: ShaderMaterial = live.water.duplicate()
		m.set_shader_parameter("refraction", (unders[i].get_parent() as SubViewport).get_texture())
		m.set_shader_parameter("reflection", (mirrors[i].get_parent() as SubViewport).get_texture())
		var one := MeshInstance3D.new()
		one.mesh = live.water_sheet.mesh
		one.material_override = m
		one.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		one.layers = SHEET << i
		one.position = live.water_sheet.position
		live.water_sheet.get_parent().add_child(one)
		sheets.append(one)

func _show_water() -> void:
	var on: bool = live.water_sheet.visible   # not while the stage is hidden
	for i in 2:
		sheets[i].visible = on
		for k: String in ["exposure", "steps", "screen_mix"]:
			(sheets[i].material_override as ShaderMaterial).set_shader_parameter(k, live.water.get_shader_parameter(k))
		for c: Camera3D in [unders[i], mirrors[i]]:
			c.get_parent().render_target_update_mode = SubViewport.UPDATE_ALWAYS if on else SubViewport.UPDATE_DISABLED
			c.fov = cameras[i].fov
			c.near = cameras[i].near
			c.keep_aspect = cameras[i].keep_aspect
		var t := cameras[i].global_transform
		unders[i].global_transform = t
		mirrors[i].global_transform = live.mirrored(t)
	# those of the whole picture; the scene switches them on again itself
	for c: Camera3D in [live.under, live.mirror]:
		c.get_parent().render_target_update_mode = SubViewport.UPDATE_DISABLED

## as the block has them now; main = the camera of the whole picture, whose settings both take over
func show_views(b: PackedByteArray, main: Camera3D) -> void:
	var from := main.get_viewport()
	var all := shown_at()
	if all.size.x < 2.0 or all.size.y < 2.0:   # no window to draw into
		return
	for i in 2:
		var o := VIEWS + ONE * i
		var p := pictures[i]
		var c := cameras[i]
		var box := Rect2(b.decode_float(o + 16), b.decode_float(o + 20), 0, 0)
		box.end = Vector2(b.decode_float(o + 24), b.decode_float(o + 28))
		if post:
			boxes[i] = box
		if i == 0:
			left_box = box
		places[i].position = all.position + box.position * all.size
		places[i].size = box.size * all.size
		var wanted := Vector2i((box.size * all.size).round()).max(Vector2i(2, 2))
		if p.size != wanted:
			p.size = wanted
		if not post:
			p.world_3d = from.find_world_3d()
			p.msaa_3d = from.msaa_3d
			p.screen_space_aa = from.screen_space_aa
			p.scaling_3d_scale = from.scaling_3d_scale
			p.positional_shadow_atlas_size = from.positional_shadow_atlas_size
		c.keep_aspect = main.keep_aspect
		var cut := b.decode_float(o + 12)   # as live_play.gd does it for the one picture
		c.near = cut if cut > 0.0 else 0.1
		c.far = main.far
		c.cull_mask = main.cull_mask & ~SIDES | (SHEET | SCREEN_PART | PART) << i
		c.environment = main.environment
		c.attributes = main.attributes
		c.fov = b.decode_float(o + 8)
		var v := b.slice(o + 48, o + ONE).to_float32_array()   # four rows; x is the other way round than here
		var right := Vector3(-v[0], v[4], v[8])
		var up := Vector3(-v[1], v[5], v[9])
		var ahead := Vector3(-v[2], v[6], v[10])
		c.global_transform = Transform3D(Basis(right, up, -ahead), -(right * v[12] + up * v[13] + ahead * v[14]))
	if live.water != null:
		if sheets.is_empty():
			_make_water()
		_show_water()
		for i in 2:
			cameras[i].cull_mask &= ~live.WATER
	if live.bloom_mat != null and glows.is_empty():
		_make_glows()
	var fade := Color.hex(b.decode_u32(1012))
	for i in 2:
		var c := cameras[i]
		if not glows.is_empty():
			glows[i].pane.position = Vector2.ZERO if post else places[i].position
			glows[i].pane.size = Vector2(pictures[i].size) if post else places[i].size
			glows[i].mat.set_shader_parameter("threshold", live.bloom_mat.get_shader_parameter("threshold"))
			lights[i].fov = c.fov
			lights[i].near = c.near
			lights[i].keep_aspect = c.keep_aspect
			lights[i].global_transform = c.global_transform
		var o := BLURS + 16 * i
		var blur := b.decode_float(o) if b.size() >= BLURS + 32 else 0.0   # a library without them: none
		show_blur(i, blur, b.decode_float(o + 4) if blur > 0.0 else 0.0, b.decode_float(o + 8) if blur > 0.0 else 1.0)
		for n in [tints[i], fades[i]]:
			n.position = places[i].position
			n.size = places[i].size
		tints[i].visible = live.water_tint != null and c.global_position.y < live.water_height
		if tints[i].visible:
			tints[i].color = live.water_tint.get_child(0).color
		fades[i].color = fade
		fades[i].visible = fade.a > 0.0

func show_blur(i: int, strength: float, from: float, over: float) -> void:
	blurs[i].visible = strength > 0.0
	if strength <= 0.0:
		return
	blurs[i].position = Vector2.ZERO if post else places[i].position
	blurs[i].size = Vector2(pictures[i].size) if post else places[i].size
	Zoom.set_values(blurs[i].material, strength, from, over, blurs[i].size)
	if post:
		return
	blurs[i].material.set_shader_parameter("box", Vector4(places[i].position.x / size.x, places[i].position.y / size.y,
			places[i].size.x / size.x, places[i].size.y / size.y))

## both halves from where the camera stands, the blur too weak to see
func try_out(main: Camera3D) -> void:
	var b := PackedByteArray()
	b.resize(BLURS + 32)
	for i in 2:
		var o := VIEWS + ONE * i
		var part := [main.fov, main.near, 0.5 * i, 0.1764, 0.5 + 0.5 * i, 0.6764]   # the places the game has them in
		for k in 6:
			b.encode_float(o + 8 + 4 * k, part[k])
		for k in 3:
			b.encode_float(o + 48 + 20 * k, 1.0)   # any turning, the real one comes below
			b.encode_float(BLURS + 16 * i + 4 * k, [0.0001, 0.0, 1.0][k])
	show_views(b, main)
	for i in 2:
		cameras[i].global_transform = main.global_transform
		if not lights.is_empty():
			lights[i].global_transform = main.global_transform
	turn(true)

func turn(on: bool) -> void:
	visible = on
	# the game copies its window once for both halves, and the big screen shows the left one
	if on and not lights.is_empty():
		live.show_fight(lights[0], left_box)
	else:
		live.show_fight(live.light)
	if post:
		for t in places:
			t.turn(on)
	for p: SubViewport in find_children("*", "SubViewport", post, false):
		p.render_target_update_mode = SubViewport.UPDATE_ALWAYS if on else SubViewport.UPDATE_DISABLED
