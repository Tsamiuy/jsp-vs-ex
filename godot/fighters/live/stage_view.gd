extends Node3D
# Loads a stage made by stage_to_godot.py (scene.json, geometry.bin, textures, game shaders), puts two fighters on it,
# takes pictures and quits. A scene built on this one (one with a function play_match) gets the finished stage and its
# camera instead.
#
# Settings, all environment variables (the match scenes have more: see the top of play.gd and live_play.gd, and for the
# fighters' effects the list in STEPS.txt of the fighters part):
#   for playing
#   STAGE             the stage's folder, default res://stage00
#   LOOK_LEVEL        2 = the full look, 1 = no glow, smaller and harder shadows, water pictures at a third of the
#                     size and without shadows in them, 0 = also the 3D picture at 70 % size (the HUD stays sharp);
#                     with LOOK=new it only changes the picture size, at 0
#   RENDER_SCALE      0.25 .. 1, the size of the 3D picture by itself
#   MODEL_DETAIL      the simpler models of far objects: 1 = at the game's own distances, 2 = twice as far, 0 = never
#   OBJECT_DISTANCE   where far objects disappear: 1 = at the game's own distances, 2 = twice as far, 0 = never
#   what to leave out: NO_WATER, NO_BLOOM (glow and rays), NO_RAYS, NO_SHADOW, NO_EFFECTS (fire, smoke, lightning).
#                     With LOOK=new only NO_EFFECTS counts
#   for trying out
#   LOOK=new          Godot's lights and shadows instead of the game's own shading; SUN, AMB = strength of sun and sky
#                     light, GI=0 = no bounced light
#   AUTO_EXPOSURE=1   brightness follows the picture as the game's program is written; the PC port does not do that.
#                     For pictures, not for a live match
#   EFFECTS           another folder that holds effects/effects.json
#   SHOW_BROKEN, SHOW_REFLECTION, SHOW_NO_PROGRAM, SHOW_MASKS   show parts that are normally left out: the remains of
#                     broken pieces (not in a live match, there the game says what is broken), parts only the water's
#                     mirror sees (no use on a stage with water unless LOOK=new), parts without a game program,
#                     one-colour parts (LOOK=new)
#   pictures (not in a match)
#   FIGHTERS          two folders below res://fighters, as 028,015; "none" = nobody. The build scripts do not make them:
#                     copy fighters/_shaders there, and for each fighter its folder from fighters/ with its .glb from
#                     models/ put in it
#   FIGHTER_SCALE     size of the fighters, default 1
#   VIEW              own cameras: x,y,z of the eye, x,y,z of the point looked at, and if wanted the lens in degrees;
#                     more cameras after a ;
#   CLOSE             the two fighters close together in the middle
#   GAME_SHOT         the camera of a picture of the running game: 1, 2 (from the other start place), start1, start2
#                     (the start of a Training match)
#   ALL_SHOTS         two more pictures from far away
#   ID_COLORS         every mesh in a colour of its own
#   measuring (not in a match)
#   CULL_CHECK        pictures and number of draws with one-sided and with two-sided parts; "one" = only one-sided
#   NO_CULL           every part from both sides, for SPEED and HOLD
#   DETAIL_TEST       near models everywhere against MODEL_DETAIL, times and draws
# SPEED graphics card time per frame of the main picture alone, without the water's and the glow's pictures
#   HOLD              stay open this many seconds
var dir := "res://stage00"
const HdPack := preload("res://hd_pack.gd")
var tex_cache := {}
var look_new := false   # LOOK=new: Godot's lights and shadows instead of the game's own shading
var motion: RefCounted   # stage_motion.gd, what moves by itself
var lamps: RefCounted   # stage_lamps.gd, the lights of attacks on the stage
var game_mats := []   # every material with a game shader: they get the exposure, see expose()
var gray: Texture2D   # stands in for a texture that is missing
var cutouts := {}   # folder -> its textures with see-through dots
var look_level := int(OS.get_environment("LOOK_LEVEL")) if OS.get_environment("LOOK_LEVEL") != "" else 2
const EXTRA_SUN := 1 << 17   # low levels: the sun without shadows, for the extra pictures only (water, AUTO_EXPOSURE)

func tex(name: String, from := "") -> Texture2D:
	if from == "":
		from = dir
	if tex_cache.has(from + name):
		return tex_cache[from + name]
	var t: Texture2D = null
	var bytes := FileAccess.get_file_as_bytes(from + "/textures/" + name)
	if bytes.size() > 0:
		if not cutouts.has(from):
			cutouts[from] = FileAccess.get_file_as_string(from + "/textures/_cutout.txt").replace("\r",
					"").split("\n")
		var dots: bool = cutouts[from].has(name)
		var mark := HdPack.mark(bytes, ("hd " if HdPack.colour(name) else "") + ("dots " if dots else ""))
		t = HdPack.same(mark)
		if t != null:
			tex_cache[from + name] = t
			return t
		if HdPack.enabled and HdPack.colour(name):
			var hd := HdPack.picture(bytes, from + "/" + name)
			if hd != null:
				t = HdPack.keep(mark, ImageTexture.create_from_image(hd))
				tex_cache[from + name] = t
				return t
		var img := Image.new()
		if img.load_dds_from_buffer(bytes) == OK:
			if dots:
				img.decompress()   # Godot ignores DXT1's see-through dots; unpacked they are kept
			t = HdPack.keep(mark, ImageTexture.create_from_image(img))
	tex_cache[from + name] = t
	return t

# Shader files are named after their text, so the same name is the same shader, whichever stage or fighter it comes
# from. They are kept on the window for the next stage. Not in a static variable: those are freed after the graphics
# part has ended, and closing hangs.
var shaders := {}
var by_text := RegEx.create_from_string("^[0-9a-f]{12}")

func shader_file(path: String) -> Shader:
	if shaders.is_empty():
		if not get_tree().root.has_meta("shaders"):
			get_tree().root.set_meta("shaders", {})
		shaders = get_tree().root.get_meta("shaders")
	var n := path.get_file()
	# older files are named after the material: the same name can be another text
	if n.begins_with("_") or not by_text.search(n):
		n = path
	if not shaders.has(n):
		shaders[n] = load(path.simplify_path())
	return shaders[n]

# the material's own numbers (gloss, cut-out limit, rim); names with "new " in front belong to the shaders of LOOK=new
func set_values(m: ShaderMaterial, values: Dictionary) -> void:
	for k: String in values:
		var v = values[k]
		m.set_shader_parameter(k.trim_prefix("new ") if look_new else k,
				Vector4(v[0], v[1], v[2], v[3]) if v is Array else v)

## A fighter's see-through mesh (glasses, wings, writing, clouds): its own shader, drawn after the stage's see-through
## parts and the backdrop of scenes; those on the finished picture not in the glow's picture. Call it when its materials
## and its shadow are set; m = the material in fighter.json, path = the mesh's name in the model
func see_through(n: MeshInstance3D, sm: ShaderMaterial, m: Dictionary, path: String, from: String) -> void:
	if look_new or not m.get("see_through", {}).has(path):
		return
	var how: Dictionary = m.see_through[path]
	sm.shader = shader_file(from + "/" + m.shader_see)
	for k: String in m.values:
		if k.begins_with("see "):
			sm.set_shader_parameter(k.trim_prefix("see "), m.values[k])
	n.sorting_offset = 1e5 + 1e3 * int(how.order)
	n.sorting_use_aabb_center = false
	if m.on_screen:
		n.layers = SCREEN
	if int(how.casts) == 0:
		n.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF

# 16 numbers of a matrix in the files -> Transform3D
func xf(q: Array) -> Transform3D:
	return Transform3D(Basis(Vector3(q[0], q[1], q[2]), Vector3(q[4], q[5], q[6]), Vector3(q[8], q[9], q[10])),
			Vector3(q[12], q[13], q[14]))

var remaster: RefCounted
var picture: TextureRect
var remaster_env := {}

func _ready() -> void:
	HdPack.start(get("source"))
	if has_method("show_block") and remaster_env.get("REMASTER", OS.get_environment("REMASTER")) == "1":
		remaster = load("res://remaster.gd").new(remaster_env)
		if "CEL_SMOOTH" in remaster.parts and remaster.explicit_parts:
			push_warning("CEL_SMOOTH is deferred. Fighter shading is unchanged.")
		if remaster.post:
			picture = remaster.picture(self, false)
	if OS.get_environment("STAGE") != "":
		dir = OS.get_environment("STAGE")
	look_new = OS.get_environment("LOOK") == "new"
	var t0 := Time.get_ticks_msec()
	var scene: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(dir + "/scene.json"))
	if scene.get("screens") != null:
		screen_info = scene["screens"]
	stage_light = scene.get("light", {})
	first_light = stage_light.duplicate()
	light_under_water = scene.get("light_under_water", {})
	if scene.get("tint_under_water") != null and not look_new:
		var c: Array = scene["tint_under_water"]
		var over := ColorRect.new()
		over.color = Color(c[0], c[1], c[2], c[3])
		over.set_anchors_preset(Control.PRESET_FULL_RECT)
		over.mouse_filter = Control.MOUSE_FILTER_IGNORE
		water_tint = CanvasLayer.new()
		water_tint.layer = -1   # over the glow (-2), under the health bars and text
		water_tint.visible = false
		water_tint.add_child(over)
		(picture.scene if picture else self).add_child(water_tint)
	preload("res://fighter_light.gd").lamps = scene.get("effect_lamps", [])
	motion = preload("res://stage_motion.gd").new(scene.get("moves", []))
	lamps = preload("res://stage_lamps.gd").new(scene.get("lamps", []))
	if not scene.get("lamps", []).is_empty():   # the fighters' lamp slot goes by it too
		preload("res://lamps.gd").stage_priority = int(scene["lamps"][0]["priority"])
	var geo := FileAccess.get_file_as_bytes(dir + "/geometry.bin")
	gray = ImageTexture.create_from_image(Image.create_from_data(1, 1, false, Image.FORMAT_RGBA8,
			PackedByteArray([128, 128, 128, 255])))
	var mats := {}
	var made := {}   # material | light map | blend -> material
	var get_mat := func(rec: Dictionary) -> Material:
		var mname: String = rec["material"]
		# a rough copy that only casts a shadow is never see-through: Godot lets such materials cast none
		var blend: bool = rec.has("blend") and int(rec.get("caster", 0)) != 2
		var key := mname + "|" + str(rec.get("lightmap", "")) + ("|" + str(rec["blend"]) if blend else "") + ("|s"
				if rec.has("receiver") else "") + ("|2" if rec.has("two_sided") else "") \
				+ ("|c" if int(rec.get("caster", 0)) == 2 else "")
		if made.has(key):
			return made[key]
		if not scene["materials"].has(mname):
			return null
		var m: Dictionary = scene["materials"][mname]
		var res: Material
		if m["shader"] != null:
			var sm := ShaderMaterial.new()
			var sf: String = m["shader"]
			if blend and m.get("shader_blend") != null:
				sf = (m["shader_blend"] as String).replace("%s", "new" if look_new else str(rec["blend"]))
			if rec.has("receiver") and not blend and not look_new and m.get("shader_us") != null:
				sf = m["shader_us"]   # with the sun's shadow
			if look_new and not sf.ends_with("_new.gdshader"):
				sf = sf.replace(".gdshader", "_new.gdshader")
			if int(rec.get("caster", 0)) == 2:   # only casts a shadow, from both sides
				sf = sf.replace(".gdshader", "_cast.gdshader")
			elif rec.has("two_sided"):
				sf = sf.replace(".gdshader", "_two.gdshader")   # the material's plain files show the front only
			var file: Array = scene.get("shader_files", {}).get(sf, [sf, {}])
			sm.shader = shader_file(dir + "/" + file[0])
			set_values(sm, m.get("values", {}))
			set_values(sm, file[1])
			if m.get("values", {}).has("m_mix"):
				two_skies.append(sm)
			for u in m["textures"]:
				var f: String = m["textures"][u]
				if f == "*TEXUNIT6" and rec.has("lightmap"):
					f = rec["lightmap"]
				var tt: Texture2D = gray if f.begins_with("*") else tex(f)
				sm.set_shader_parameter(u, tt if tt != null else gray)
				if f in FIGHT_PICTURES:
					big_screens.append([sm, u])
			if int(m.get("light_slots", 0)) > 0:
				sm.set_shader_parameter("attack_lights", lamps.table)
			motion.add_picture(sm)
			game_mats.append(sm)
			res = sm
		else:   # only with SHOW_NO_PROGRAM
			var std := StandardMaterial3D.new()
			std.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
			std.cull_mode = BaseMaterial3D.CULL_DISABLED
			res = std
		made[key] = res
		return res
	var root := Node3D.new()
	add_child(root)
	var mesh_no := 0
	var shapes: RefCounted = load("res://stage_shapes.gd").new()
	var cast_only := StandardMaterial3D.new()
	cast_only.cull_mode = BaseMaterial3D.CULL_DISABLED
	# as in the game: a rough shape throws its shadow with the faces turned away from the sun, unless marked two-sided
	var cast_back: StandardMaterial3D = cast_only.duplicate()
	cast_back.cull_mode = BaseMaterial3D.CULL_FRONT
	var detail_by := float(OS.get_environment("MODEL_DETAIL")) if OS.get_environment("MODEL_DETAIL") != "" else 1.0
	var gone_by := float(OS.get_environment("OBJECT_DISTANCE")) if OS.get_environment("OBJECT_DISTANCE") != "" else 1.0
	detail = null
	if (detail_by > 0.0 or gone_by > 0.0) and scene.get("distances", []).size() > 0:
		detail = load("res://stage_detail.gd").new(scene["distances"], detail_by, gone_by)
		# Distance checks need the viewport with the main camera.
		(picture.scene if picture else self).add_child(detail)
	for rec in scene["meshes"] + (scene.get("far_meshes", []) if detail != null and detail_by > 0.0 else []):
		mesh_no += 1
		# drawn in the water's mirror picture (2, and the ref_mode copies: only there)
		var refl := int(rec.get("reflection", 0))
		var only_mirror := refl == 2 or (refl != 0 and str(rec["name"]).contains("ref_mode"))
		if only_mirror and (look_new or scene.get("water") == null) and OS.get_environment("SHOW_REFLECTION") == "":
			continue
		if scene["materials"].get(rec["material"],
				{}).get("shader") == null and OS.get_environment("SHOW_NO_PROGRAM") == "":
			continue   # the stage file has no program for this material, so the game has nothing to draw it with
		if rec.has("broken") and OS.get_environment("SHOW_BROKEN") == "" and pieces == null:
			continue   # only there after something broke
		if scene["materials"].get(rec["material"], {}).get("mask",
				false) and look_new and OS.get_environment("SHOW_MASKS") == "":
			# its program writes one fixed colour: the rough shadow copies (caster 2), a sky's backdrop, black fillings
			continue
		var mt: Material = null
		if OS.get_environment("ID_COLORS") != "":
			var idm := StandardMaterial3D.new()
			idm.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
			idm.cull_mode = BaseMaterial3D.CULL_DISABLED
			var k: int = mesh_no
			idm.albedo_color = Color8(k % 256, 64 + (k / 256) * 64, 200)
			mt = idm
		else:
			mt = get_mat.call(rec)
			if int(rec.get("caster", 0)) == 2 and (mt == null
					or scene["materials"].get(rec["material"], {}).get("mask", false)):
				# a rough shape that only casts; those with a picture (leaves) keep their own program, it cuts the holes
				mt = cast_only if rec.has("two_sided") else cast_back
		var am: ArrayMesh = shapes.shape(geo, rec, mt)
		var mi := MeshInstance3D.new()
		mi.mesh = am
		mi.name = str(rec["name"]).replace("|", "_").replace(":", "_")
		if rec.has("matrix"):
			mi.transform = xf(rec["matrix"])
		if scene.get("water") != null and not look_new:
			mi.layers = MIRRORED if only_mirror else (1 | MIRRORED if refl != 0 else 1)
		if rec.has("blend"):   # see-through parts: in the game's order, before any effect
			mi.sorting_offset = -1e7 + 5e4 * int(rec.get("order", 0))
			mi.sorting_use_aabb_center = false
			# drawn after the tone map: not in the glow's picture and not under the water; in the mirror picture only
			# if marked for it
			if str(rec["blend"]).ends_with("_screen") and not look_new:
				mi.layers = SCREEN | (mi.layers & MIRRORED)
		# it shows the light picture, so it cannot be in there
		if scene["materials"].get(rec["material"], {}).get("textures",
				{}).values().any(func(f): return f in FIGHT_PICTURES):
			mi.layers = SCREEN
		root.add_child(mi)
		if rec.has("chains") and rec["chains"][0] != null:
			motion.add(mi, rec["chains"][0])
		if pieces != null:
			note_piece(rec, mi)
		var light_slots := 0 if look_new else int(scene["materials"].get(rec["material"], {}).get("light_slots", 0))
		if light_slots > 0:
			lamps.add(mi, light_slots, rec["light_box"])
		var lit: bool = scene["materials"].get(rec["material"], {}).get("lit", false) and not rec.has("blend")
		mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_DOUBLE_SIDED if lit \
				else GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		mi.gi_mode = GeometryInstance3D.GI_MODE_STATIC if lit else GeometryInstance3D.GI_MODE_DISABLED
		# 0 casts nothing (its shadow is in the light map), 1 casts, 2 is a rough copy that only casts
		if not look_new:
			mi.cast_shadow = [GeometryInstance3D.SHADOW_CASTING_SETTING_OFF,
					GeometryInstance3D.SHADOW_CASTING_SETTING_DOUBLE_SIDED, GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY][int(rec.get("caster", 0))]
		if rec.has("instances"):
			if not rec.has("chains") or rec["chains"][0] == null:
				mi.transform = xf(rec["instances"][0])
			if rec.has("doors"):
				screen_part(rec, 0, mi)
			if detail != null:
				mi.reparent(detail.place(rec["levels"][0], root), false)
			for k in range(1, rec["instances"].size()):
				var more := MeshInstance3D.new()
				more.mesh = am
				more.cast_shadow = mi.cast_shadow
				more.gi_mode = mi.gi_mode
				more.layers = mi.layers
				more.sorting_offset = mi.sorting_offset
				more.sorting_use_aabb_center = mi.sorting_use_aabb_center
				more.transform = xf(rec["instances"][k])
				(root if detail == null else detail.place(rec["levels"][k], root)).add_child(more)
				if rec.has("chains") and rec["chains"][k] != null:
					motion.add(more, rec["chains"][k])
				if pieces != null:
					note_piece(rec, more)
				if light_slots > 0:
					lamps.add(more, light_slots, rec["light_box"])
				if rec.has("doors"):
					screen_part(rec, k, more)
	if OS.get_environment("NO_EFFECTS") == "" and OS.get_environment("ID_COLORS") == "":   # the stage's fire and smoke
		var fx: Node3D = load("res://stage_fx.gd").new()
		motion.effects = fx
		add_child(fx)
		print("effects placed ", fx.build(OS.get_environment("EFFECTS") if OS.get_environment("EFFECTS") != ""
				else dir, look_new))
		if fx.motion != null:
			fx.motion.ahead = motion.ahead   # one clock: the smoke stays with the train
	for s: DoorScreen in screens:
		s.shown(OS.get_environment("SHOW_BROKEN") != "")
	if pieces != null and pieces.is_empty():
		print("no numbers of breakable pieces: this stage was converted by an older version, convert it again")
	print("different shaders ", shaders.size())
	lamps.sort_pieces()
	print("stage built in ms ", Time.get_ticks_msec() - t0, " meshes ", scene["meshes"].size(), " materials ",
			made.size())
	var env := WorldEnvironment.new()
	env.environment = Environment.new()
	env.environment.background_mode = Environment.BG_COLOR
	# the game clears to black; the sky of stage 10 lies half see-through on it
	env.environment.background_color = Color(0.4, 0.55, 0.8) if look_new else Color(0, 0, 0)
	if OS.get_environment("ID_COLORS") != "":
		env.environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	add_child(env)
	if look_new:
		new_lighting(env.environment, scene)
	elif scene.has("sun_dir"):
		game_shadow(scene["sun_dir"])
	if not look_new and OS.get_environment("ID_COLORS") == "":
		mix_screen_colours(env.environment)
	if scene.get("exposure") != null:
		auto_key = scene["exposure"]["key"]
		auto_offset = scene["exposure"]["offset"]
	var cam := Camera3D.new()
	cam.far = 5000.0   # as in the game
	cam.near = 0.1
	if picture:
		picture.attach(cam)
	else:
		add_child(cam)
	main_cam = cam
	# parts meant only for the water's mirror; with water on, add_water() leaves them out too
	cam.cull_mask &= ~MIRRORED
	if look_level < 2:
		# without water the camera has every bit, and a second sun without shadows would fill them in
		cam.cull_mask &= ~EXTRA_SUN
	var share := float(OS.get_environment("RENDER_SCALE")) if OS.get_environment("RENDER_SCALE") != "" else (0.7
			if look_level <= 0 else 1.0)
	if share < 1.0:
		get_viewport().scaling_3d_scale = clampf(share, 0.25, 1.0)
	if picture:
		picture.sync_settings()
	if not look_new:
		if scene.get("water") != null and OS.get_environment("NO_WATER") == "":
			add_water(scene["water"], cam)
		var glow: bool = scene.get("bloom") != null and OS.get_environment("NO_BLOOM") == ""
		# nothing else reads this picture, and it is the whole stage once more
		if (glow and look_level >= 2) or OS.get_environment("AUTO_EXPOSURE") == "1":
			light = extra_picture((cam.cull_mask & ~RAW & ~SCREEN) | (0 if look_level >= 2 else EXTRA_SUN), 4)
		show_fight(light)
		if picture and water and light:
			# The light picture also samples the water.
			for c: Camera3D in [under, mirror]:
				c.get_parent().reparent(light.get_parent(), false)
		if glow:
			if look_level >= 2:
				add_bloom(scene["bloom"])
			for kind in ["god_ray", "lens_ray"]:
				if scene.get(kind) != null and OS.get_environment("NO_RAYS") == "":
					add_rays(scene[kind])
	if has_method("play_match"):   # a scene built on this one takes over here
		await call("play_match", cam)
		return
	# fighters and stages share one unit (about a metre)
	var fs := float(OS.get_environment("FIGHTER_SCALE")) if OS.get_environment("FIGHTER_SCALE") != "" else 1.0
	# the stage's own two start places (player 1, player 2)
	var starts := []
	for a in scene["starts"]["start"]:
		starts.append(Vector3(a[0], a[1], a[2]))
	print("starts ", starts)
	var who := OS.get_environment("FIGHTERS").split(",") if OS.get_environment("FIGHTERS") != "" \
			else PackedStringArray(["028", "015"])
	if OS.get_environment("CLOSE") != "":   # stand the two close together in the middle
		var c0: Vector3 = (starts[0] + starts[1]) * 0.5
		var dir01: Vector3 = (starts[1] - starts[0]).normalized()
		starts = [c0 - dir01 * 1.6, c0 + dir01 * 1.6]
	if OS.get_environment("GAME_SHOT").ends_with("2"):
		who.reverse()
	var stand := [starts[0], starts[1]]
	# at the start of a Training match the fighters do not stand on the stage's start places but 1.66 to their right
	if OS.get_environment("GAME_SHOT").begins_with("start"):
		var way: Vector3 = (starts[1] - starts[0]) * (-1.0 if OS.get_environment("GAME_SHOT").ends_with("2") else 1.0)
		var to_right := Vector3(way.x, 0, way.z).normalized().rotated(Vector3.UP,
				deg_to_rad(14.0)).cross(Vector3.UP) * 1.66
		if OS.get_environment("GAME_SHOT").ends_with("2"):
			to_right = -to_right
		stand = [on_ground(starts[0] + to_right), on_ground(starts[1] - to_right)]
	for i in 2:
		add_fighter(who[i % who.size()], stand[i], stand[1 - i], fs)
	var mid: Vector3 = (starts[0] + starts[1]) * 0.5
	var side: Vector3 = (starts[1] - starts[0]).cross(Vector3.UP).normalized()
	var back: Vector3 = (starts[0] - starts[1]).normalized()
	var shots := [[starts[1] - back * 4.5 - side * 0.8 + Vector3(0, 2.2, 0), starts[0] + Vector3(0, 2.5, 0), "fight"],
			[starts[0] + back * 4.5 + side * 0.8 + Vector3(0, 2.2, 0), starts[1] + Vector3(0, 2.5, 0), "behind"]]
	if OS.get_environment("CLOSE") != "":
		var ahead: Vector3 = -back
		shots = [[starts[0] + back * 3.6 + side * 1.6 + Vector3(0, 1.9, 0), starts[1] + Vector3(0, 1.2, 0), "play"],
				[starts[1] + ahead * 3.6 - side * 1.6 + Vector3(0, 1.9, 0), starts[0] + Vector3(0, 1.2, 0), "close2"]]
		if scene.has("sun_dir"):
			var sd: Array = scene["sun_dir"]
			var from_sun := Vector3(-sd[0], 0, -sd[2]).normalized()
			var c := mid * Vector3(1, 0, 1) + Vector3(0, starts[0].y, 0)
			shots.append([c + from_sun.rotated(Vector3.UP, 0.9) * 6.5 + Vector3(0, 2.6, 0), c + Vector3(0, 0.9, 0),
					"duel"])
	if OS.get_environment("GAME_SHOT") != "":   # the camera of one picture of the game, worked out from it
		if OS.get_environment("GAME_SHOT").ends_with("2"):   # seen from the other start place
			back = -back
			starts = [starts[1], starts[0]]
		var fwd := (-back).rotated(Vector3.UP, deg_to_rad(9.2))
		var eye: Vector3 = starts[0] - fwd * 4.04 + Vector3(0, 0.2, 0)
		cam.fov = 39.5
		shots = [[eye, eye + fwd + Vector3(0, tan(deg_to_rad(15.4)), 0), "game"]]
		# the camera of a match start in Training, from the view matrices in saved frames of stages 04 and 06
		if OS.get_environment("GAME_SHOT").begins_with("start"):
			cam.fov = 35.98
			fwd = Vector3(-back.x, 0, -back.z).normalized().rotated(Vector3.UP, deg_to_rad(14.0))   # level
			eye = starts[0] - fwd * 4.96 + fwd.cross(Vector3.UP) * 1.72
			eye.y = stand[1 if OS.get_environment("GAME_SHOT").ends_with("2") else 0].y + 1.27
			shots = [[eye, eye + fwd, OS.get_environment("GAME_SHOT")]]
	if ray_info.has("sun") and OS.get_environment("GAME_SHOT") == "":   # towards the sun, for its rays
		var to_sun: Vector3 = (ray_sun - mid).normalized()
		var stand_at := mid + Vector3(0, 3, 0)
		shots.append([stand_at, stand_at + to_sun + Vector3(0, -0.12, 0), "sun"])
	# the last lens given counts for all views
	if OS.get_environment("VIEW") != "":
		shots = []
		for part in OS.get_environment("VIEW").split(";"):
			var q := part.split_floats(",")
			if q.size() > 6:
				cam.fov = q[6]
			shots.append([Vector3(q[0], q[1], q[2]), Vector3(q[3], q[4], q[5]), "view%d" % shots.size()])
	# the same places with the game's one-sided parts and with everything seen from both sides
	if OS.get_environment("CULL_CHECK") != "":
		# from both start places the camera of GAME_SHOT=start1 / start2 (same numbers, wider lens), and one 9 higher
		var look_at_it := []
		for turn in 2:
			var w: Vector3 = (starts[1 - turn] - starts[turn]) * Vector3(1, 0, 1)
			w = w.normalized().rotated(Vector3.UP, deg_to_rad(14.0))
			var e: Vector3 = starts[turn] - w * 4.96 + w.cross(Vector3.UP) * 1.72
			e.y = stand[turn].y + 1.27
			look_at_it.append([e, e + w, "start%d" % (turn + 1)])
			look_at_it.append([e + Vector3(0, 9, 0), starts[1 - turn], "high%d" % (turn + 1)])
		look_at_it.append([mid + Vector3(0, 60, 25), mid, "above"])
		cam.fov = 60.0
		for way in (["one"] if OS.get_environment("CULL_CHECK") == "one" else ["one", "both"]):
			if way == "both":
				for q in game_mats:
					if q.shader.code.contains("cull_back"):
						q.shader.code = q.shader.code.replace("cull_back", "cull_disabled")
			for s in look_at_it:
				cam.position = s[0]
				cam.look_at(s[1])
				await expose(game_mats)
				for i in 15:
					await get_tree().process_frame
				get_viewport().get_texture().get_image().save_png(ProjectSettings.globalize_path(dir + "_cull_" + s[2]
						+ "_" + way + ".png"))
				print("draws ", s[2], " ", way, " ",
						RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME))
		get_tree().quit(0)
		return
	if OS.get_environment("ALL_SHOTS") != "":
		shots += [[Vector3(0, 1500, 2600), Vector3(0, 0, 0), "overview"],
				[Vector3(0, 300, 900), Vector3(0, 100, 0), "ground"]]
	for s in shots:
		cam.position = s[0]
		cam.look_at(s[1])
		if OS.get_environment("ID_COLORS") == "" and not look_new:
			await expose(game_mats)
		for i in (90 if look_new else 15):   # the new lighting needs some frames to settle
			await get_tree().process_frame
		var img := get_viewport().get_texture().get_image()
		img.save_png(ProjectSettings.globalize_path(dir + "_" + s[2] + ("_new" if look_new else "")
				+ ("_ids" if OS.get_environment("ID_COLORS") != "" else "") + ".png"))
		print("picture ", s[2])
	if OS.get_environment("DETAIL_TEST") != "" and detail != null and detail_by > 0.0:
		await compare_detail(cam, starts)
	if OS.get_environment("NO_CULL") != "":
		for q in game_mats:
			if q.shader.code.contains("cull_back"):
				q.shader.code = q.shader.code.replace("cull_back", "cull_disabled")
	if OS.get_environment("SPEED") != "":   # graphics-card time per frame, for comparing the two looks
		var rid := get_viewport().get_viewport_rid()
		RenderingServer.viewport_set_measure_render_time(rid, true)
		var g := 0.0
		for i in 120:
			await get_tree().process_frame
			if i >= 20:
				g += RenderingServer.viewport_get_measured_render_time_gpu(rid)
		print("graphics card ms per frame ", g / 100.0, " at ", get_viewport().get_visible_rect().size)
	if OS.get_environment("HOLD") != "":
		print("holding")
		await get_tree().create_timer(OS.get_environment("HOLD").to_float()).timeout
	get_tree().quit(0)

# The game's automatic brightness: exposure = key / (geometric mean of the picture's brightness + offset).
# Key and offset are the stage's own (its post-effect file). Without AUTO_EXPOSURE the mean counts as 0, so the exposure
# is a fixed number per stage, see expose().
var auto_key := 0.36
var auto_offset := 0.06

# The game's water: a flat sheet that mixes a picture of the scene without the water (from the same camera) with one
# seen from below the surface (a camera mirrored at the water's height, only the meshes marked for it). Both hold light
# values, not screen colours: the shaders see it from the camera's layer bits, cleared for it (look_params.py, RAW_BIT
# and MIRROR_BIT).
const MIRRORED := 1 << 1
const WATER := 1 << 2
## The big screen of stage 09 shows the running fight: the game copies the light values of the picture so far into the
## place of this texture. Here the small light picture of the glow stands in for that copy.
const FIGHT_PICTURES := ["render.dds", "uv_monitor_2p_template.dds"]   # the full stage, the smaller one of 2 Players
var big_screens := []   # [material, its texture's name]

## which light picture the big screen shows, by its camera, and the part of the game's window that camera fills
func show_fight(from: Camera3D, box := Rect2(0, 0, 1, 1)) -> void:
	if from == null:
		return
	for b: Array in big_screens:
		b[0].set_shader_parameter(b[1], (from.get_parent() as SubViewport).get_texture())
		b[0].set_shader_parameter("fight_on", true)
		b[0].set_shader_parameter("fight_box", Vector4(box.position.x, box.position.y, box.size.x, box.size.y))

const SCREEN := 1 << 3   # see-through parts the game draws after the tone map
const RAW := 1 << 19
const MIRROR := 1 << 18
var water: ShaderMaterial
var water_sheet: MeshInstance3D
var water_height := 0.0
var water_steps := 0.0   # game frames since the start
var main_cam: Camera3D
var detail: Node = null   # stage_detail.gd, the simpler models at a distance
var under: Camera3D   # the scene without the water
var mirror: Camera3D   # seen from below the surface
var followers: Array[Camera3D] = []   # cameras that go where the main camera goes

# A second picture of the scene in light values / 4, for the glow, the average brightness and the water.
# mask = what the camera sees, divide = how much smaller than the window.
func extra_picture(mask: int, divide: int) -> Camera3D:
	var c := small_picture(mask, Vector2i(get_viewport().get_visible_rect().size) / divide,
			picture.scene if picture else self)
	followers.append(c)
	return c

## the same for a camera somebody else moves; home = the node it belongs to
func small_picture(mask: int, size: Vector2i, home: Node) -> Camera3D:
	var vp := SubViewport.new()
	vp.size = size
	vp.use_hdr_2d = true
	vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	home.add_child(vp)
	var c := Camera3D.new()
	c.cull_mask = mask
	c.environment = Environment.new()   # black where only screen-colour parts are (the skies of stages 06 and 10)
	c.environment.background_mode = Environment.BG_COLOR
	c.environment.background_color = Color(0, 0, 0)
	c.near = main_cam.near
	c.far = main_cam.far
	vp.add_child(c)
	c.current = true
	return c

# The game's glow (Postprocess Bloom, func_0053F924): from a quarter-size picture of the light values take
# colour * (brightness - threshold), blur it three times in a row and add the three to the finished picture.
var light: Camera3D   # takes that picture; also measured for AUTO_EXPOSURE
var bloom_mat: ShaderMaterial
var bloom_offset := 0.5   # the glow's threshold; with AUTO_EXPOSURE the average brightness is added to it

var glow_layer: CanvasLayer

var two_skies: Array[ShaderMaterial] = []   # skies with a second picture (stage 07)

## how much of the second picture the game shows now, 0 to 1
func show_second_sky(share: float) -> void:
	for m in two_skies:
		m.set_shader_parameter("m_mix", Vector4.ONE * clampf(share, 0.0, 1.0))

## the layers of the live picture: off while another picture is shown in place of the scene, or they would stay over it
## with the glow of the last moment
func show_glow(on: bool) -> void:
	layers_on = on
	if picture:
		picture.turn(on)
	if glow_layer != null:
		glow_layer.visible = on
		for vp in glow_pictures:   # nobody sees them then
			vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS if on else SubViewport.UPDATE_DISABLED
	if water_tint != null:
		water_tint.visible = on and is_under

const GLOW_HEAD := """shader_type canvas_item;
uniform sampler2D from : filter_linear, repeat_disable;
"""
const GLOW_BRIGHT := GLOW_HEAD + """uniform float threshold;
void fragment() {
	vec3 c = textureLod(from, UV, 0.0).rgb * 4.0;
	COLOR = vec4(clamp(c * max(dot(c, vec3(0.2125, 0.7154, 0.0721)) - threshold, 0.0), 0.0, 1.0), 1.0);
}
"""
const GLOW_ROWS := GLOW_HEAD + """uniform vec3 middle;
uniform vec3 at[3];
uniform vec3 much[3];
void fragment() {
	int k = int(UV.x * 3.0);
	vec2 uv = vec2(fract(UV.x * 3.0), UV.y);
	float px = 1.0 / float(textureSize(from, 0).x);
	vec3 sum = textureLod(from, uv, 0.0).rgb * middle[k];
	for (int n = 0; n < 3; n++) {
		vec2 to = vec2(at[n][k] * px, 0.0);
		sum += (textureLod(from, uv - to, 0.0).rgb + textureLod(from, uv + to, 0.0).rgb) * much[n][k];
	}
	COLOR = vec4(sum, 1.0);
}
"""
const GLOW_COLUMNS := GLOW_HEAD + """uniform vec3 middle;
uniform vec3 at[3];
uniform vec3 much[3];
uniform vec3 strength;
void fragment() {
	float px = 1.0 / float(textureSize(from, 0).y);
	vec3 sum = vec3(0.0);
	for (int k = 0; k < 3; k++) {
		vec2 uv = vec2((float(k) + UV.x) / 3.0, UV.y);
		vec3 one = textureLod(from, uv, 0.0).rgb * middle[k];
		for (int n = 0; n < 3; n++) {
			vec2 to = vec2(0.0, at[n][k] * px);
			one += (textureLod(from, uv - to, 0.0).rgb + textureLod(from, uv + to, 0.0).rgb) * much[n][k];
		}
		sum += one * strength[k];
	}
	COLOR = vec4(sum, 1.0);
}
"""

## one step of the glow: a picture of its own, made from another one; wide = how many times as wide, fine = 16 bit
func glow_step(from: SubViewport, wide: int, fine: bool, code: String, home: Node) -> Dictionary:
	var vp := SubViewport.new()
	vp.size = Vector2i(from.size.x * wide, from.size.y)
	vp.disable_3d = true
	vp.use_hdr_2d = fine
	vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	home.add_child(vp)
	if picture:
		from.reparent(vp, false)
	var m := ShaderMaterial.new()
	m.shader = Shader.new()
	m.shader.code = code
	m.set_shader_parameter("from", from.get_texture())
	var r := ColorRect.new()
	r.size = vp.size
	r.material = m
	vp.add_child(r)
	return {"vp": vp, "mat": m}

func add_bloom(b: Dictionary) -> void:
	bloom_info = b
	bloom_offset = b["threshold"]
	var made := make_glow(light.get_parent(), b, picture.scene if picture else self)
	bloom_mat = made.mat
	glow_pictures = made.pictures
	if OS.get_environment("AUTO_EXPOSURE") != "1":   # that one measures the light picture all the time
		glow_pictures.append(light.get_parent())
	glow_layer = CanvasLayer.new()
	glow_layer.layer = -2   # over the 3D picture, under everything else: zoom blur, health bars and text
	(picture.scene if picture else self).add_child(glow_layer)
	made.pane.set_anchors_preset(Control.PRESET_FULL_RECT)
	glow_layer.add_child(made.pane)

var bloom_info := {}
var glow_pictures: Array[SubViewport] = []

## the glow of one light picture (see small_picture()): pane = what to lay over the finished picture, mat = the material
## with the threshold, pictures = its steps
func make_glow(from: SubViewport, b: Dictionary, home: Node) -> Dictionary:
	from.msaa_3d = Viewport.MSAA_4X
	# Three steps, together the same sums as one blur over 13 x 13 dots with three widths, for a quarter of the reads:
	# what is bright enough; the rows, the three widths side by side in one picture; the columns, with their sum.
	var bright := glow_step(from, 1, true, GLOW_BRIGHT, home)
	var rows := glow_step(bright.vp, 3, true, GLOW_ROWS, home)
	var both := glow_step(rows.vp, 1, false, GLOW_COLUMNS, home)
	bright.mat.set_shader_parameter("threshold", b["threshold"])
	# half a kernel per width, two neighbours in one filtered read: weight of the middle, then place and weight of the
	# pairs 1 2, 3 4 and 5 6
	var middle := Vector3.ZERO
	var at: Array[Vector3] = []
	var much: Array[Vector3] = []
	for k in 3:
		at.append(Vector3.ZERO)
		much.append(Vector3.ZERO)
	var width := 0.0
	for k in 3:
		width += float(b["blur"][k])
		var each := 1.0 / sqrt(TAU * width)
		middle[k] = each
		for n in 3:
			var near := each * exp(-pow(2 * n + 1, 2) / (2.0 * width))
			var far := each * exp(-pow(2 * n + 2, 2) / (2.0 * width))
			much[n][k] = near + far
			at[n][k] = 2 * n + 1 + far / (near + far)
	for m: ShaderMaterial in [rows.mat, both.mat]:
		m.set_shader_parameter("middle", middle)
		m.set_shader_parameter("at", at)
		m.set_shader_parameter("much", much)
	both.mat.set_shader_parameter("strength", Vector3(b["strength"][0], b["strength"][1], b["strength"][2]))
	var glow := TextureRect.new()
	glow.texture = both.vp.get_texture()
	glow.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	glow.texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR
	glow.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var add := CanvasItemMaterial.new()
	add.blend_mode = CanvasItemMaterial.BLEND_MODE_ADD
	glow.material = add
	var steps: Array[SubViewport] = [bright.vp, rows.vp, both.vp]
	return {"pane": glow, "mat": bright.mat, "pictures": steps}

# The game's sun rays and lens rays: effects of the main camera, see stage_rays.gd
var ray_info := {}
var ray_sun := Vector3.ZERO
var ray_effects: Array[CompositorEffect] = []

func add_rays(g: Dictionary) -> void:
	ray_info = g
	ray_sun = Vector3(g["sun"][0], g["sun"][1], g["sun"][2])
	var c := main_cam.compositor if main_cam.compositor != null else Compositor.new()
	ray_effects.append(load("res://stage_rays.gd").new(g))
	c.compositor_effects = c.compositor_effects + [ray_effects[-1]]
	main_cam.compositor = c

## off while the game does not draw the stage (Victory Burst, scenes of Ultimate Attacks): the rays belong to its sky,
## and nothing shows the water's pictures
func show_rays(on: bool) -> void:
	for e in ray_effects:
		e.enabled = on
	_water_pictures()

## only the water's sheet shows its two pictures of the scene: none are made while the stage is hidden
func _water_pictures() -> void:
	if water == null:
		return
	var mode := SubViewport.UPDATE_ALWAYS if water_sheet.visible else SubViewport.UPDATE_DISABLED
	for c: Camera3D in [under, mirror]:
		var vp: SubViewport = c.get_parent()
		if vp.render_target_update_mode != mode:
			vp.render_target_update_mode = mode

func add_water(w: Dictionary, cam: Camera3D) -> void:
	water_height = w["height"]
	cam.cull_mask = 1 | WATER | SCREEN | RAW | MIRROR
	var by := 1 if look_level >= 2 else 3
	under = extra_picture(1 | MIRROR | (0 if look_level >= 2 else EXTRA_SUN), by)
	mirror = extra_picture(MIRRORED | (0 if look_level >= 2 else EXTRA_SUN), by)
	water = ShaderMaterial.new()
	water.shader = load(dir + "/shaders/_water.gdshader")
	water.set_shader_parameter("waves", tex("_waves.dds"))
	water.set_shader_parameter("refraction", (under.get_parent() as SubViewport).get_texture())
	water.set_shader_parameter("reflection", (mirror.get_parent() as SubViewport).get_texture())
	game_mats.append(water)
	var sheet := PlaneMesh.new()
	sheet.size = Vector2(1600, 1600)
	sheet.material = water
	var mi := MeshInstance3D.new()
	mi.name = "water"
	mi.mesh = sheet
	mi.position.y = water_height
	mi.layers = WATER
	mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(mi)
	water_sheet = mi

func _process(delta: float) -> void:
	if main_cam == null:
		return
	motion.move(delta)
	lamps.update()
	var t := main_cam.global_transform
	for c in followers:
		c.fov = main_cam.fov
		c.keep_aspect = main_cam.keep_aspect
		c.global_transform = t
	if water == null:
		return
	go_under(t.origin.y < water_height and not in_scene)   # the scenes of Ultimate Attacks have no stage round them
	water_steps += delta * 30.0   # the game moves the waves once per frame
	water.set_shader_parameter("steps", water_steps)
	_water_pictures()
	mirror.global_transform = mirrored(t)

## mirrored at the water; the up axis is turned round once more so it stays a normal camera (picture upside down)
func mirrored(t: Transform3D) -> Transform3D:
	var f := Vector3(1, -1, 1)
	return Transform3D(Basis(t.basis.x * f, -(t.basis.y * f), t.basis.z * f),
			t.origin * f + Vector3(0, 2.0 * water_height, 0))

# The original look only needs the sun for its shadow; the shaders take nothing but the shadow from it.
func game_shadow(sd: Array) -> void:
	var sun := DirectionalLight3D.new()
	add_child(sun)
	suns.append(sun)
	sun.look_at_from_position(Vector3.ZERO, Vector3(sd[0], sd[1], sd[2]), Vector3.UP)
	sun.shadow_enabled = OS.get_environment("NO_SHADOW") == ""
	sun.shadow_blur = 0.1   # the game's edge is hard
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_2_SPLITS
	sun.directional_shadow_split_1 = 0.15   # the game's near map reaches about 22, its far map about 150
	sun.directional_shadow_max_distance = 150.0
	RenderingServer.directional_shadow_atlas_set_size(4096 if look_level >= 2 else 2048, look_level < 2)
	if look_level < 2:
		RenderingServer.directional_soft_shadow_filter_set_quality(RenderingServer.SHADOW_QUALITY_HARD)
		sun.layers = RAW   # only the main camera has this bit; the other pictures get a sun that casts no shadow
		var plain_sun := sun.duplicate() as DirectionalLight3D
		plain_sun.shadow_enabled = false
		plain_sun.layers = EXTRA_SUN
		add_child(plain_sun)
		suns.append(plain_sun)
	if remaster:
		remaster.shadows(sun, look_level)

# Gives every shader the exposure. Call it again after adding materials; with AUTO_EXPOSURE also after a new view.
func expose(game_mats: Array) -> void:
	for i in 4:
		await get_tree().process_frame
	# stays 0 without AUTO_EXPOSURE, as in the PC port: that never hands this average back, so its picture is always at
	# full exposure
	var avg := 0.0
	if light != null and OS.get_environment("AUTO_EXPOSURE") == "1":
		var img := (light.get_parent() as SubViewport).get_texture().get_image()   # light values / 4
		img.convert(Image.FORMAT_RGBAF)
		img.generate_mipmaps()   # the game averages the picture down to 20 x 11 first
		img.resize(20, 11, Image.INTERPOLATE_TRILINEAR)
		var sum := 0.0
		for y in 11:
			for x in 20:
				var c := img.get_pixel(x, y)
				sum += log(max(4.0 * (c.r * 0.2125 + c.g * 0.7154 + c.b * 0.0721), 0.0001))
		avg = exp(sum / 220.0)
	var e: float = auto_key / maxf(avg + auto_offset, 0.0001)
	if bloom_mat != null:
		bloom_mat.set_shader_parameter("threshold", avg + bloom_offset)
	print("average brightness ", avg, " exposure ", e)
	for m in game_mats:
		m.set_shader_parameter("exposure", e)
		m.set_shader_parameter("screen_mix", true)   # see mix_screen_colours()

# The game mixes see-through parts (night skies, stars, smoke) in finished screen colours, Godot in light, where faint
# stars come out far too bright and added glows too dark. So the shaders (uniform screen_mix) write screen colours as
# they are, the graphics card mixes those, and this table takes back the light-to-screen step Godot does at the very
# end. Costs nothing.
func mix_screen_colours(e: Environment) -> void:
	var v := PackedFloat32Array()
	for i in 4096:
		var c := Color(i / 4095.0, 0, 0).srgb_to_linear().r
		v.append_array([c, c, c, 1.0])
	e.adjustment_enabled = true
	e.adjustment_color_correction = ImageTexture.create_from_image(Image.create_from_data(4096, 1, false,
			Image.FORMAT_RGBAF, v.to_byte_array()))


# A fighter's shaders have no stage numbers of their own: light, shadow colours, fog and brightness curve come from
# here.
var stage_light := {}

# For the Victory Burst and most scenes of Ultimate Attacks the game puts the stage's light away and takes one fixed
# light, the same on every stage: a white sun of strength 1 from one side, white light from all sides of strength 0.11,
# one shadow colour and one brightness curve. Afterwards the stage's own values come back.
const SCENE_LIGHT := {
	"sun_dir": [0.8, -0.6, 0.0],
	"st_sun": [1.0, 1.0, 1.0, 1.0],
	"st_ambient": [0.11, 0.11, 0.11, 1.0],
	"st_shadow_color": [0.0784, 0.0784, 0.051, 0.0],
	"gamma": 2.2,
	"exposure_full": 7.2,
}
var own_light := {}
var lit_mats := []   # every material that set_light() has filled
var suns := []   # the lights that cast the shadows
var in_scene := false
var first_light := {}   # stage_light as the stage's file has it
var light_under_water := {}   # the values that differ while the camera is below the water
var water_tint: CanvasLayer   # the colour over the whole picture then
var is_under := false
var layers_on := true

func scene_light(on: bool) -> void:
	if on == in_scene:
		return
	in_scene = on
	if own_light.is_empty():
		own_light = stage_light
	if not own_light.has("sun_dir"):
		return
	stage_light = own_light.merged(SCENE_LIGHT, true) if on else own_light
	for m in lit_mats:
		set_light(m, SCENE_LIGHT.keys())
	var d: Array = stage_light["sun_dir"]
	for s in suns:
		s.look_at_from_position(Vector3.ZERO, Vector3(d[0], d[1], d[2]), Vector3.UP)

## the stage's own programs look at the camera themselves, the fighters' take the haze under water from here
func go_under(below: bool) -> void:
	if below == is_under:
		return
	is_under = below
	if water_tint != null:
		water_tint.visible = below and layers_on
	for k: String in light_under_water:
		stage_light[k] = light_under_water[k] if below else first_light[k]
		if not own_light.is_empty():
			own_light[k] = stage_light[k]
	if not light_under_water.is_empty():
		for m in lit_mats:
			set_light(m, light_under_water.keys())

func set_light(m: ShaderMaterial, which: Array = []) -> void:
	if which.is_empty():
		lit_mats.append(m)
	for k in stage_light if which.is_empty() else which:
		var v = stage_light[k]
		if v is Array:
			v = Vector2(v[0], v[1]) if v.size() == 2 else Vector3(v[0], v[1],
					v[2]) if v.size() == 3 else Vector4(v[0], v[1], v[2], v[3])
		m.set_shader_parameter(k, v)

func add_fighter(num: String, at: Vector3, towards: Vector3, size: float) -> void:
	var from := "res://fighters/" + num
	var file := ""
	for f in DirAccess.get_files_at(from):
		if f.ends_with(".glb"):
			file = f
	var doc := GLTFDocument.new()
	var st := GLTFState.new()
	if file == "" or doc.append_from_file(ProjectSettings.globalize_path(from + "/" + file), st) != OK:
		return
	var man := doc.generate_scene(st)
	add_child(man)
	var info: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(from + "/fighter.json"))["materials"]
	for n in man.find_children("*", "MeshInstance3D", true, false):
		var pth := str(n.get_meta("extras", {}).get("jstars_path", ""))
		if pth.contains("bind_equipment") or pth.contains("bindequipment") or pth.contains("face_hide"):
			n.visible = false
			continue
		var made := ArrayMesh.new()
		var names := []
		for k in n.mesh.get_surface_count():
			var mname: String = n.mesh.surface_get_material(k).resource_name if n.mesh.surface_get_material(k) else ""
			names.append(mname)
			var tool := SurfaceTool.new()   # the game's normal maps need tangents, the .glb has none
			tool.create_from(n.mesh, k)
			tool.generate_tangents()
			made = tool.commit(made)
			if info.has(mname):
				var sm := ShaderMaterial.new()
				sm.shader = shader_file(from + "/" + info[mname]["shader_new" if look_new else "shader"])
				set_values(sm, info[mname].get("values", {}))
				for u in info[mname]["textures"]:
					var f: String = info[mname]["textures"][u]
					var tt: Texture2D = gray if f.begins_with("*") else tex(f, from)
					sm.set_shader_parameter(u, tt if tt != null else gray)
				set_light(sm)
				game_mats.append(sm)
				made.surface_set_material(k, sm)
			else:
				made.surface_set_material(k, n.mesh.surface_get_material(k))
		n.mesh = made
		n.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_DOUBLE_SIDED
		for k in names.size():
			if info.has(names[k]):
				see_through(n, made.surface_get_material(k), info[names[k]], pth, from)
		n.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
	man.scale = Vector3(size, size, size)   # the .glb files are mirrored (X turned like the stages)
	var spot := Node3D.new()
	add_child(spot)
	man.reparent(spot, false)
	spot.position = at
	spot.look_at(Vector3(towards.x, at.y, towards.z), Vector3.UP, true)
	preload("res://fighter_light.gd").follow(man)
	for ap in man.find_children("*", "AnimationPlayer", true, false):
		for a in ap.get_animation_list():
			if a.contains("00_00_stand"):
				ap.speed_scale = 2.0   # the game steps body motions at 60 a second; the files are stamped 30
				ap.play(a)
				ap.advance(0.4)
				ap.pause()
				break


# The new look: a real sun with soft shadows, light that bounces off the ground, darker corners, glow.
func new_lighting(e: Environment, scene: Dictionary) -> void:
	var sd: Array = scene["sun_dir"]
	var ls: Array = scene["lights"]
	var sc: Array = ls[1]["color"]
	var sun := DirectionalLight3D.new()
	add_child(sun)
	sun.look_at_from_position(Vector3.ZERO, Vector3(sd[0], sd[1], sd[2]), Vector3.UP)
	sun.light_color = Color(sc[0], sc[1], sc[2]).lerp(Color.WHITE, 0.45)
	sun.light_energy = float(OS.get_environment("SUN")) if OS.get_environment("SUN") != "" else 5.0
	sun.light_angular_distance = 0.6   # soft edges that widen with distance
	sun.shadow_enabled = true
	sun.shadow_blur = 1.0
	sun.shadow_bias = 0.03
	sun.shadow_normal_bias = 1.0
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
	sun.directional_shadow_max_distance = 250.0
	sun.directional_shadow_blend_splits = true
	RenderingServer.directional_shadow_atlas_set_size(8192, false)
	RenderingServer.directional_soft_shadow_filter_set_quality(RenderingServer.SHADOW_QUALITY_SOFT_ULTRA)
	var ac: Array = ls[0]["color"]
	var warm := Color(sc[0], sc[1], sc[2])
	warm = warm / maxf(warm.r, maxf(warm.g, warm.b))
	var up := Color(1.0, 0.94, 0.95).lerp(warm, 0.15)   # fill light in the stage's own light colour
	var psm := ProceduralSkyMaterial.new()
	psm.sky_top_color = up
	psm.sky_horizon_color = up
	psm.ground_horizon_color = psm.sky_horizon_color * 0.6
	psm.ground_bottom_color = up * 0.45
	psm.sun_angle_max = 0.0
	e.sky = Sky.new()
	e.sky.sky_material = psm
	e.background_mode = Environment.BG_SKY
	e.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	e.ambient_light_energy = 1.0
	e.background_energy_multiplier = float(OS.get_environment("AMB")) if OS.get_environment("AMB") != "" else 2.0
	e.tonemap_exposure = 1.4
	var gi := OS.get_environment("GI") != "0"
	e.sdfgi_enabled = gi
	e.sdfgi_min_cell_size = 0.4
	e.sdfgi_use_occlusion = true
	e.sdfgi_read_sky_light = true
	e.sdfgi_bounce_feedback = 0.4
	e.sdfgi_energy = 1.2
	e.ssao_enabled = true
	e.ssao_radius = 0.9
	e.ssao_intensity = 2.5
	e.glow_enabled = true
	e.glow_intensity = 0.35
	e.glow_hdr_threshold = 1.0
	e.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	e.tonemap_white = 4.0
	get_viewport().msaa_3d = Viewport.MSAA_4X
	get_viewport().use_taa = true

# DETAIL_TEST: near models everywhere against the simpler ones at a distance, in turns in the same
# run, so that other work on the PC hits both alike. Middle value of the frames. From both starts and from the middle,
# four ways each.
func compare_detail(cam: Camera3D, starts: Array) -> void:
	var ports: Array[RID] = [get_viewport().get_viewport_rid()]
	for c in find_children("*", "SubViewport", true, false):
		ports.append(c.get_viewport_rid())
	for r in ports:
		RenderingServer.viewport_set_measure_render_time(r, true)
	var out := [[], []]
	for at in [starts[0], (starts[0] + starts[1]) * 0.5, starts[1]]:
		for turn in 4:
			cam.position = at + Vector3(0, 1.8, 0)
			cam.look_at(cam.position + Vector3.FORWARD.rotated(Vector3.UP, turn * PI / 2 + 0.3))
			var rows := [[], []]
			for again in 3:
				for k in 2:
					detail.near_only = k == 0
					for i in 22:
						await get_tree().process_frame
						if i >= 10:
							var gpu := 0.0
							var cpu := RenderingServer.get_frame_setup_time_cpu()
							for r in ports:
								gpu += RenderingServer.viewport_get_measured_render_time_gpu(r)
								cpu += RenderingServer.viewport_get_measured_render_time_cpu(r)
							rows[k].append([gpu, cpu, RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME),
									RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME)])
			for k in 2:
				var mid := []
				for v in 4:
					var all: Array = rows[k].map(func(x): return x[v])
					all.sort()
					mid.append(all[all.size() / 2])
				out[k].append(mid)
	for k in 2:
		var sum := [0.0, 0.0, 0.0, 0.0]
		var worst := [0.0, 0.0, 0.0, 0.0]
		for m in out[k]:
			for v in 4:
				sum[v] += m[v] / out[k].size()
				worst[v] = maxf(worst[v], m[v])
		print("DETAIL ", "near only" if k == 0 else "by distance",
				" | average gpu ms %.2f cpu ms %.2f draws %d triangles %d | highest gpu ms %.2f cpu ms %.2f draws %d triangles %d" % (sum + worst))
	detail.near_only = false

# The stage's own height under a place (the start places give only one height, on stage 00 the ground falls away beside
# them).
func on_ground(at: Vector3) -> Vector3:
	var best := -INF
	for m in find_children("*", "MeshInstance3D", true, false):
		if not m.is_visible_in_tree() or m.mesh == null:
			continue
		var box: AABB = m.global_transform * m.get_aabb()
		if at.x < box.position.x or at.x > box.end.x or at.z < box.position.z or at.z > box.end.z \
				or box.position.y > at.y + 2.0 or box.end.y < at.y - 6.0 or box.size.x > 3000.0:
			continue
		var tri: TriangleMesh = m.mesh.generate_triangle_mesh()
		if tri == null:
			continue
		var back: Transform3D = m.global_transform.affine_inverse()
		var hit := tri.intersect_segment(back * (at + Vector3(0, 2, 0)), back * (at - Vector3(0, 6, 0)))
		if not hit.is_empty():
			best = maxf(best, (m.global_transform * hit["position"]).y)
	return at if best == -INF else Vector3(at.x, best, at.z)


## Breakable pieces: set `pieces` to {} before the stage is built and the remains are built too, hidden; then number of
## a piece (the converter stores the numbers with each mesh, the running game uses the same ones) -> its meshes.
var pieces = null

func note_piece(rec: Dictionary, mi: MeshInstance3D) -> void:
	mi.visible = not rec.has("broken")
	for number in rec.get("pieces", []):
		pieces.get_or_add(int(number), []).append(mi)


## Stage 11: behind each of 24 doors stands a screen with one of 38 pictures, there once the door is broken. The game
## deals them out by chance in every match. set_pictures() takes the running game's numbers, until then they are dealt
## here.
var screens: Array[DoorScreen] = []
var screen_info := {}   # "screens" of scene.json: doors (numbers of their pieces), pictures, material and its texture

class DoorScreen:
	var parts: Array[MeshInstance3D] = []
	var front: ShaderMaterial   # shows the picture
	var texture := ""
	var picture := ""
	var load_picture: Callable
	## as the door's own meshes: true = the door is whole. Stands in the list of breakable pieces beside them
	var visible := true:
		set(whole):
			visible = whole
			shown(not whole)

	func shown(on: bool) -> void:
		if on and front != null:
			front.set_shader_parameter(texture, load_picture.call(picture))
		for m in parts:
			m.visible = on

func screen_part(rec: Dictionary, instance: int, mi: MeshInstance3D) -> void:
	if screens.is_empty():
		for door in screen_info.doors:
			var s := DoorScreen.new()
			s.texture = screen_info.texture
			s.load_picture = tex
			screens.append(s)
			if pieces != null:
				pieces.get_or_add(int(door), []).append(s)
		var deal := range(1, screen_info.pictures.size() + 1)
		deal.shuffle()
		set_pictures(PackedByteArray(deal.slice(0, screens.size())))
	var screen := screens[screen_info.doors.find(rec["doors"][instance])]
	screen.parts.append(mi)
	if rec["material"] == screen_info.material and mi.mesh.surface_get_material(0) is ShaderMaterial:
		screen.front = mi.mesh.surface_get_material(0).duplicate()
		mi.material_override = screen.front
		game_mats.append(screen.front)

## numbers: per door the picture, from 1; 0 = not known
var dealt := PackedByteArray()

func set_pictures(numbers: PackedByteArray) -> void:
	if numbers == dealt:
		return
	dealt = numbers
	for i in mini(screens.size(), numbers.size()):
		if numbers[i] > 0 and numbers[i] <= screen_info.pictures.size():
			var s := screens[i]
			s.picture = screen_info.pictures[numbers[i] - 1]
			if not s.visible:
				s.shown(true)
