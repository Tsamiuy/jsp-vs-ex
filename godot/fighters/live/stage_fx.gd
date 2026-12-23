extends Node3D
## The fire, smoke and lightning a J-Stars stage places (effects/effects.json from stage_effects.py).
## Everything moves in the vertex shader: one MultiMesh per part of an effect, no script work per frame.
## Fields (all from the .efd2r file): "per" pictures every every[0] + 0..every[1] seconds, "most" at once; each first waits
## wait[0] + 0..wait[1] s (the lightning: up to 10; a waiting one counts among "most"), then lives life[0] + 0..life[1] s,
## fades in and out over fade[0] / fade[1] s, starts at offset +- box and moves along dir (+- dir_spread) with speed units per
## step, plus speed[2] per step (30 steps a second). Type 0 parts stay for good. The effect's Z points against the node's Z.
const CODE := "shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, shadows_disabled, fog_disabled, skip_vertex_transform, %s;
uniform sampler2D tex : source_color, filter_linear_mipmap, repeat_disable;
uniform bool light_math; uniform bool along; uniform bool stays; uniform bool random_cell; uniform bool stands; uniform bool glow_pass;
uniform vec2 cells; uniform float tex_time; uniform float period; uniform float delay; uniform float unit;
uniform vec2 life; uniform vec2 fade; uniform vec2 wait; uniform vec3 offset; uniform vec3 box; uniform vec3 dir; uniform vec3 dir_spread; uniform vec3 speed;
uniform vec3 size; uniform vec2 turn; uniform vec3 area; uniform vec3 area_mid;
uniform int scale_n; uniform float scale_t[4]; uniform vec4 scale_v[4]; uniform vec4 scale_s[4];
uniform int color_n; uniform float color_t[4]; uniform vec4 color_v[4]; uniform vec4 color_s[4];
varying flat vec4 cell; varying flat vec4 tint;
float rnd(vec2 p) { vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973)); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
vec4 key(int n, float times[4], vec4 v[4], vec4 s[4], vec4 r, float t) {
	for (int i = 0; i < n - 1; i++) {
		if (t < times[i]) return mix(v[i] + s[i] * r, v[i + 1] + s[i + 1] * r, t / max(times[i], 1e-4));
		t -= times[i];
	}
	return v[n - 1] + s[n - 1] * r;
}
void vertex() {
	// INSTANCE_CUSTOM: when in the period this one starts, a number of its own, speed, seconds it has run already
	float t = TIME * INSTANCE_CUSTOM.z + INSTANCE_CUSTOM.w - delay - INSTANCE_CUSTOM.x;
	float round_no = stays ? 0.0 : floor(t / period);
	float age = stays ? t : t - round_no * period;
	vec2 s = vec2(INSTANCE_CUSTOM.y * 17.0 + 3.0, mod(round_no, 997.0) * 5.0 + 1.0);
	vec4 a = vec4(rnd(s), rnd(s + 11.3), rnd(s + 23.7), rnd(s + 31.1)), b = vec4(rnd(s + 41.9), rnd(s + 53.2), rnd(s + 67.4), rnd(s + 71.8)), c = vec4(rnd(s + 83.6), rnd(s + 97.1), rnd(s + 5.7), rnd(s + 13.9));
	if (!stays) age -= wait.x + wait.y * fract(a.x * 7.0 + c.y * 5.0);
	float ends = stays ? 1e9 : life.x + life.y * a.w;
	float alpha = 1.0;
	if (!stays) alpha = clamp(age / max(fade.x, 1e-3), 0.0, 1.0) * clamp((ends - age) / max(fade.y, 1e-3), 0.0, 1.0);
	bool on = t >= 0.0 && age >= 0.0 && age <= ends;
	float first = 30.0 * (speed.x + speed.y * b.w), slow = 900.0 * speed.z;
	float moving = slow < 0.0 ? min(age, -first / slow) : age;
	vec3 way = dir + dir_spread * (b.xyz * 2.0 - 1.0); bool aimed = length(dir) > 0.0; way = aimed ? normalize(way) : vec3(0.0);
	vec3 at = offset + box * (a.xyz - 0.5) + area_mid + area * (c.xyz * 2.0 - 1.0) + way * (first * moving + 0.5 * slow * moving * moving);
	mat4 mv = VIEW_MATRIX * MODEL_MATRIX;
	vec3 middle = (mv * vec4(at, 1.0)).xyz;
	vec2 up = vec2(0.0, 1.0);
	if (along) { vec3 d = aimed ? mat3(mv) * way : mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0);      // no direction of its own: upright (chimney and clock flames, candles, lightning)
		 up = length(d.xy) > 1e-4 ? normalize(d.xy) : up; }
	float w = turn.x + turn.y * c.w; up = vec2(up.x * cos(w) - up.y * sin(w), up.x * sin(w) + up.y * cos(w));
	vec2 wide = size.xy * key(scale_n, scale_t, scale_v, scale_s, b, age).xy * unit * length(MODEL_MATRIX[0].xyz);
	VERTEX = on ? middle + vec3(vec2(up.y, -up.x) * VERTEX.x * wide.x + up * (VERTEX.y + (stands ? 0.5 : 0.0)) * wide.y, 0.0) : vec3(0.0);
	NORMAL = vec3(0.0, 0.0, 1.0);
	tint = key(color_n, color_t, color_v, color_s, c, age) / 128.0; tint.a *= alpha;
	float many = cells.x * cells.y, n = random_cell ? floor(c.z * many) : floor((stays ? fract(age / max(tex_time, 1e-3)) : min(age / max(tex_time, 1e-3), 0.9999)) * many);
	cell = vec4(mod(n, cells.x) / cells.x, floor(n / cells.x) / cells.y, 1.0 / cells.x, 1.0 / cells.y);
}
void fragment() {
	vec4 t = texture(tex, cell.xy + UV * cell.zw);
	vec3 c = clamp(pow(t.rgb, vec3(1.0 / 2.2)) * tint.rgb, 0.0, 4.0);
	float a = clamp(t.a * tint.a, 0.0, 1.0);
	ALBEDO = light_math ? pow(c * a, vec3(1.6)) : pow(c, vec3(2.2));      // as in effect.gd: the game adds display values, Godot light
	if (glow_pass && (CAMERA_VISIBLE_LAYERS & (1u << 19u)) != 0u) ALBEDO = light_math ? c * a : c;      // stage_view.gd mix_screen_colours(): the picture is mixed in display values
	if (glow_pass && (CAMERA_VISIBLE_LAYERS & (1u << 19u)) == 0u) ALBEDO *= 0.25;      // the picture stage_view.gd takes its glow from holds light / 4
	// Godot mixes light, the game screen values: dark smoke needs more cover for the same look (exact for black)
	ALPHA = light_math ? 1.0 : glow_pass ? a : mix(1.0 - pow(1.0 - a, 2.2), a, clamp(dot(c, vec3(0.3333)), 0.0, 1.0));
}"
const MIX := ["blend_mix", "blend_add", "blend_mix", "blend_sub"]
var shaders := {}
const LEFT_OUT := ["map_05/4"]      # stage 09's smoke: it is pushed 1375 units away from its node, not understood where to

var glow_pass := true
func build(dir: String, with_lights: bool) -> int:
	glow_pass = not with_lights
	var file := dir + "/effects/effects.json"
	if not FileAccess.file_exists(file): return 0
	var data: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(file))
	var pictures := {}
	for name in data.layers:
		if name in LEFT_OUT: continue
		var places: Array = data.places.filter(func(p): return p.effect == name)
		var order := 0
		for p in data.layers[name]:
			order += 1
			if int(p.kind) & 0x800:
				if with_lights: _lights(p, places)
				continue
			var number := int(p.texture)
			if not pictures.has(number):
				var im := Image.new(); im.load_dds_from_buffer(FileAccess.get_file_as_bytes("%s/effects/%03d.dds" % [dir, number])); pictures[number] = ImageTexture.create_from_image(im)
			_part(p, places, pictures[number], order)
	return data.places.size()

func _place(q: Array) -> Transform3D:
	var b := Basis(Vector3(q[0], q[1], q[2]), Vector3(q[4], q[5], q[6]), Vector3(q[8], q[9], q[10]))
	return Transform3D(b * Basis.from_scale(Vector3(1, 1, -1)), Vector3(q[12], q[13], q[14]))

func _part(p: Dictionary, places: Array, picture: Texture2D, order: int) -> void:
	var every: float = p.every[0] + p.every[1] * 0.5
	var stays := every <= 0.0 or float(p.life[0]) <= 0.0
	var per := maxi(int(p.per), 1)
	var live: float = p.life[0] + p.life[1]
	var busy: float = live + p.wait[0] + p.wait[1] * 0.5           # on average; a slot is used again after that
	var rounds := 1 if stays else clampi(ceili(busy / every - 0.001), 1, maxi(int(p.most) / per, 1))
	var period := maxf(maxf(rounds * every, busy), 0.001)
	var mm := MultiMesh.new(); mm.transform_format = MultiMesh.TRANSFORM_3D; mm.use_custom_data = true; mm.mesh = QuadMesh.new()
	var each := rounds * per; mm.instance_count = places.size() * each
	for i in places.size():
		var at := _place(places[i].matrix); at.basis = at.basis.scaled(Vector3.ONE * places[i].scale)
		for k in each:
			mm.set_instance_transform(i * each + k, at)
			mm.set_instance_custom_data(i * each + k, Color(float(k / per) * every, float(i * 131 + k), places[i].speed, places[i].ran + float(i) * 0.37))
	var kind: int = int(p.blend)
	if not shaders.has(kind): shaders[kind] = Shader.new(); shaders[kind].code = CODE % MIX[kind]
	var m := ShaderMaterial.new(); m.shader = shaders[kind]; m.render_priority = order
	var v3 := func(a): return Vector3(a[0], a[1], a[2])
	var values := {"tex": picture, "light_math": kind & 1 == 1, "along": int(p.along) == 1, "stays": stays, "random_cell": int(p.cell_mode) == 3, "cells": Vector2(p.cells[0], p.cells[1]),
		"tex_time": p.tex_time, "period": period, "wait": Vector2(p.wait[0], minf(p.wait[1], period - live - p.wait[0])), "delay": p.delay, "unit": p.unit * p.grow, "stands": int(p.stands) == 1, "glow_pass": glow_pass, "life": Vector2(p.life[0], p.life[1]), "fade": Vector2(p.fade[0], p.fade[1]),
		"offset": v3.call(p.offset), "box": v3.call(p.box), "dir": v3.call(p.dir), "dir_spread": v3.call(p.dir_spread), "speed": v3.call(p.speed),
		"size": v3.call(p.size[0][1]), "turn": Vector2(p.rotation[0][1][2], p.rotation[0][2][2]), "area": Vector3.ZERO, "area_mid": Vector3.ZERO}
	if int(p.type) == 0:           # the velocity track of a type 0 part is a place (the lightning: +-200 round its node; Likely)
		var w: Array = p.velocity[0][1]; var s: Array = p.velocity[0][2]
		values.area = v3.call(s).abs() * 0.5; values.area_mid = v3.call(w) + v3.call(s) * 0.5
	for n in values: m.set_shader_parameter(n, values[n])
	for n in ["scale", "color"]:
		var times := PackedFloat32Array(); var v := PackedVector4Array(); var s := PackedVector4Array()
		for k in 4:
			var key: Array = p[n][mini(k, p[n].size() - 1)]
			times.append(key[0]); v.append(Vector4(key[1][0], key[1][1], key[1][2], key[1][3])); s.append(Vector4(key[2][0], key[2][1], key[2][2], key[2][3]))
		m.set_shader_parameter(n + "_n", mini(p[n].size(), 4)); m.set_shader_parameter(n + "_t", times); m.set_shader_parameter(n + "_v", v); m.set_shader_parameter(n + "_s", s)
	var node := MultiMeshInstance3D.new(); node.multimesh = mm; node.material_override = m; node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	node.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
	var box := AABB(_place(places[0].matrix).origin, Vector3.ZERO)
	for q in places: box = box.expand(_place(q.matrix).origin)
	node.custom_aabb = box.grow(1000.0 if int(p.type) == 0 and values.area.length() > 0.0 else 60.0); add_child(node)

func _lights(p: Dictionary, places: Array) -> void:
	# colour and strength from track 9, reach from track 8; only for the look with Godot's own lights (the strength is by eye)
	var c: Array = p.light[0][1]
	for q in places:
		var l := OmniLight3D.new(); l.light_color = Color(c[0] / 255.0, c[1] / 255.0, c[2] / 255.0); l.light_energy = 8.0 * c[3] / 64.0
		l.omni_range = p.reach[0][1][0] * p.grow; l.position = _place(q.matrix).origin; add_child(l)
