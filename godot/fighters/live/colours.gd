extends RefCounted
## Other colours for a fighter's materials while the game has them on (its colour files "ce_NN": edge glows, flashes,
## Luffy's black arms). The block of live_link.h lists for the first six fighters what runs, in the order it is laid on:
## a group of materials ("event" in fighter.json, -1 = all) and the numbers that count in place of the materials' own.
## show() is called once a picture; a material goes back to its own numbers when nothing runs.
const AT := 147408
const SIZE := 32 + 6 * 6 * 48

static func show(m: Dictionary, b: PackedByteArray, i: int) -> void:
	stone(m, b.decode_u32(112 + 96 * i + 84) >> 24 & 15 == 4)
	if i >= 6 or b.size() < AT + SIZE:
		return
	var n := clampi(b.decode_s32(AT + 4 * i), 0, 6)
	var now := b.slice(AT + 32 + 288 * i, AT + 32 + 288 * i + 48 * n)
	if now == m.get("colours", PackedByteArray()):
		return
	m.colours = now
	if not m.has("own"):
		m.own = _own(m)
	for s: ShaderMaterial in m.own:
		var v: Dictionary = m.own[s].duplicate()
		var group: int = s.get_meta("event", -1)
		for k in n:
			var o := 48 * k
			var to := now.decode_s32(o)
			var has := now.decode_u32(o + 4)
			if to != -1 and to != group:
				continue
			if has & 1:
				v.m_tint = Vector4(now.decode_float(o + 8), now.decode_float(o + 12), now.decode_float(o + 16), 1.0)
			if has & 2:
				v.m_gloss_power = Vector4.ONE * now.decode_float(o + 20)
				v.m_gloss = Vector4.ONE * now.decode_float(o + 24)
			if has & 4:
				v.m_rim = Vector4(now.decode_float(o + 28), now.decode_float(o + 32), now.decode_float(o + 36),
						now.decode_float(o + 40))
		for k in v:
			s.set_shader_parameter(k, v[k])

## a fighter's other set of colours: n = its number, 0 = the usual one. The pictures that differ lie beside the usual
## ones in the folder textures_<n>; one that is not there stays as it is. tex(name, folder) reads a picture
static func dress(m: Dictionary, n: int, tex: Callable) -> void:
	m.tex = tex
	if n == m.get("set", 0):
		return
	m.set = n
	for x in m.meshes:
		if x[0].mesh == null:
			continue
		for k in x[0].mesh.get_surface_count():
			var s: Material = x[0].mesh.surface_get_material(k)
			if not s is ShaderMaterial:
				continue
			var names: Dictionary = s.get_meta("textures", {})
			for u in names:
				var f: String = names[u]
				if f.begins_with("*"):
					continue
				var t: Texture2D = tex.call("../textures_%d/%s" % [n, f], m.from) if n > 0 else null
				if t == null:
					t = tex.call(f, m.from)
				if t != null:
					s.set_shader_parameter(u, t)

## the fighter's form: some materials show more of a second picture then (veins, wrinkles; "form_mix" in fighter.json)
static func change(m: Dictionary, form: int) -> void:
	if form == m.get("mixed_for", 0):
		return
	m.mixed_for = form
	for x in m.meshes:
		if x[0].mesh == null:
			continue
		for k in x[0].mesh.get_surface_count():
			var s: Material = x[0].mesh.surface_get_material(k)
			if s is ShaderMaterial and s.has_meta("form_mix"):
				s.set_shader_parameter("m_mix", Vector4.ONE * float(s.get_meta("form_mix")[clampi(form, 0, 3)]))

static func _own(m: Dictionary) -> Dictionary:
	var out := {}
	for x in m.meshes:
		if x[0].mesh == null:
			continue
		for k in x[0].mesh.get_surface_count():
			var s: Material = x[0].mesh.surface_get_material(k)
			if s is ShaderMaterial:
				var v := {}
				for u in ["m_tint", "m_gloss_power", "m_gloss", "m_rim"]:
					var w = s.get_shader_parameter(u)
					if w != null:
						v[u] = w
				out[s] = v
	return out

## A fighter whom an attack turns to stone. The game changes to a second set of its programs then (their names end in
## "_sStone"): each does all the usual work and lays one stone picture over it in the end, lit from one side only. While
## he is stone each surface gets a material that draws just that; what it needs to know it has from the usual one.
const STONE := "../../002_hancock/textures/metamo_18.dds"   # it lies with the fighter who has the attack
const STONE_CODE := """
varying vec3 stone; varying vec4 fog_left;
uniform sampler2D tex0 : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D relief_picture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D stone_picture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 m_cut_below = vec4(-1.0);
uniform bool relief = false;
void fragment() {
	if ((CAMERA_VISIBLE_LAYERS & (1u << 18u)) == 0u
			&& (INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).y < water_height) { discard; }
	if (texture(tex0, UV).a <= m_cut_below.x) { discard; }
	vec3 n = NORMAL;
	if (relief) {
		vec2 d = texture(relief_picture, UV).wy * 2.0 - 1.0;
		n = normalize(TANGENT * d.x + BINORMAL * d.y + NORMAL * sqrt(max(1.0 - dot(d, d), 0.0)));
	}
	float lit = dot(n, -normalize((VIEW_MATRIX * vec4(sun_dir, 0.0)).xyz)) * 0.5 + 0.5;
	stone = texture(stone_picture, UV).rgb * lit;
	fog_left = (CAMERA_VISIBLE_LAYERS & (1u << 19u)) == 0u ? vec4(0.0, 0.0, 0.0, -1.0) : fog_step(
			(INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).xyz, INV_VIEW_MATRIX[3].xyz, VERTEX.z);
	ALBEDO = vec3(1.0);
}
void light() {
	if (LIGHT_IS_DIRECTIONAL) { DIFFUSE_LIGHT = finish(stone, fog_left); }
}
"""
static var stone_shaders := {}

static func stone(m: Dictionary, on: bool) -> void:
	if on == m.get("stone", false) or not m.has("tex"):
		return
	m.stone = on
	if not on:
		for x in m.before:
			x[0].set_surface_override_material(x[1], x[2])
		return
	m.before = []
	var picture: Texture2D = m.tex.call(STONE, m.from)
	if picture == null:
		return
	for x in m.meshes:
		if x[0].mesh == null:
			continue
		for k in x[0].mesh.get_surface_count():
			var was: Material = x[0].get_surface_override_material(k)
			var s := (was if was != null else x[0].mesh.surface_get_material(k)) as ShaderMaterial
			if s == null or s.shader == null:
				continue
			var its := _stone_shader(s.shader)
			if its.is_empty():
				continue
			var to := ShaderMaterial.new()
			to.shader = its.shader
			for u in its.uniforms:
				var v = s.get_shader_parameter(u)
				if v != null:
					to.set_shader_parameter(u, v)
			to.set_shader_parameter("stone_picture", picture)
			if its.relief != "":
				to.set_shader_parameter("relief", true)
				to.set_shader_parameter("relief_picture", s.get_shader_parameter(its.relief))
			m.before.append([x[0], k, was])
			x[0].set_surface_override_material(k, to)

## the stone program with the light, fog and brightness of a usual one: all in front of the material's own numbers.
## Empty for see-through parts and what is not lit: these stay as they are
static func _stone_shader(from: Shader) -> Dictionary:
	if stone_shaders.has(from):
		return stone_shaders[from]
	var code := from.code
	var end := code.find("uniform vec4 m_")
	var other := code.find("varying vec3 in_shade")
	if end < 0 or other >= 0 and other < end:
		end = other
	stone_shaders[from] = {}
	if other < 0 or end < 0 or code.contains("hint_screen_texture"):
		return {}
	var text := code.left(end) + STONE_CODE
	if not stone_shaders.has(text):
		stone_shaders[text] = Shader.new()
		stone_shaders[text].code = text
	# a relief picture is known by how it is read: only y and w
	var read := RegEx.create_from_string("texture\\((tex\\d), [^\\n]*\\n\\s*[rh]\\[\\d+\\]\\.yw = ").search(code)
	var names: Array = stone_shaders[text].get_shader_uniform_list().map(func(u): return u.name)
	stone_shaders[from] = {shader = stone_shaders[text], uniforms = names, relief = read.get_string(1) if read else ""}
	return stone_shaders[from]
