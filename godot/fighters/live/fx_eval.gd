extends RefCounted
## The movement of the effect pictures, worked out on the graphics card. Three lists go in:
##   book  = one entry for each part of the effect files, written once (entry() below): fixed numbers, then the keys of its tracks with their chances
##   heads = one entry of 8 x 4 numbers for each running part, every picture (effect.gd head())
##   pics  = 4 numbers a picture: which one it is of its part, when it was born, how long it lives, its running number;  who = the running part of each picture
## and the list fx_pass.gd draws from comes out (96 bytes a picture). Everything by chance comes from chance(seed, which), so a picture needs no memory of its own.
const TRACKS := ["size", "scale", "rotation", "velocity", "color", "track1", "track2", "track17"]
const UP_FRAME := Basis(Vector3(1, 0, 0), Vector3(0, 0, -1), Vector3(0, 1, 0))      # an upright part: its +Z is up, its +Y points back against the direction (Akainu's flames, Sasuke's smoke)
const EVAL := "#version 450
layout(local_size_x = 64) in;
layout(set = 0, binding = 0, std430) restrict readonly buffer Book { vec4 book[]; };
layout(set = 0, binding = 1, std430) restrict readonly buffer Heads { vec4 heads[]; };
layout(set = 0, binding = 2, std430) restrict readonly buffer Pics { vec4 pics[]; };
layout(set = 0, binding = 3, std430) restrict readonly buffer Who { int who[]; };
struct Pic { vec4 x; vec4 y; vec4 z; vec4 o; vec4 tint; vec4 cell; };
layout(set = 0, binding = 4, std430) restrict writeonly buffer To { Pic to[]; };
layout(push_constant, std430) uniform P { vec4 eye; vec4 up; vec4 back; ivec4 many; } cam;
const mat3 UP_FRAME = mat3(vec3(1, 0, 0), vec3(0, 0, -1), vec3(0, 1, 0));
float chance(uint seed, uint which) { uint h = seed * 747796405u + which * 2891336453u + 1u; h ^= h >> 16; h *= 2246822507u; h ^= h >> 13; h *= 3266489909u; h ^= h >> 16; return float(h >> 8) / 16777216.0; }
vec4 pick(int k, uint seed, uint which) {
	vec4 v = book[k], s = book[k + 1]; float mode = book[k + 2].y;
	if (s != vec4(0.0)) {
		if (s.x == s.y && s.y == s.z && s.x != 0.0 && mode != 9.0) v += vec4(vec3(chance(seed, which) * s.x), s.w * chance(seed, which + 3u));
		else v += s * vec4(chance(seed, which), chance(seed, which + 1u), chance(seed, which + 2u), chance(seed, which + 3u));
	}
	if (mode == 2.0) v.y = v.x;
	return v;
}
vec4 track(int b, int n, uint seed, float t) {
	vec4 a = book[b + 8 + n]; int many = int(a.x), k = b + int(a.y); uint which = 16u + uint(n) * 64u;
	if (many == 1) return pick(k, seed, which);
	if (a.z > 0.0) t -= a.z * floor(t / a.z);
	for (int i = 0; i < many - 1; i++) {
		float len = book[k + i * 3 + 2].x;
		if (t < len) return mix(pick(k + i * 3, seed, which + uint(i) * 4u), pick(k + i * 3 + 3, seed, which + uint(i) * 4u + 4u), t / len);
		t -= len;
	}
	return pick(k + (many - 1) * 3, seed, which + uint(many - 1) * 4u);
}
mat3 euler(vec3 r) {
	vec3 c = cos(r), s = sin(r);
	return mat3(c.y, 0, -s.y, 0, 1, 0, s.y, 0, c.y) * mat3(1, 0, 0, 0, c.x, s.x, 0, -s.x, c.x) * mat3(c.z, s.z, 0, -s.z, c.z, 0, 0, 0, 1);
}
vec3 turn(vec3 v, vec3 a, float w) { return v * cos(w) + cross(a, v) * sin(w) + a * dot(a, v) * (1.0 - cos(w)); }
void main() {
	uint me = gl_GlobalInvocationID.x; if (me >= uint(cam.many.x)) return;
	Pic q; q.x = q.y = q.z = q.o = q.tint = vec4(0.0); q.cell = vec4(0, 0, 1, 1); q.o.w = 1.0;
	int g = who[me] * 8; vec4 pic = pics[me], h3 = heads[g + 3], h4 = heads[g + 4], h5 = heads[g + 5], h6 = heads[g + 6];
	float time = h3.x, t = time - pic.y, life = pic.z;
	if (!(t >= -0.0001 && t < life - 0.0001)) { to[me] = q; return; }
	t = max(t, 0.0);
	int b = int(h3.z), bits = int(h3.w); uint base = uint(h5.w), seed = base * 65599u + uint(pic.x) + 1u;
	mat3 here = transpose(mat3(heads[g].xyz, heads[g + 1].xyz, heads[g + 2].xyz)); vec3 at0 = vec3(heads[g].w, heads[g + 1].w, heads[g + 2].w);
	vec4 b0 = book[b], b1 = book[b + 1], b2 = book[b + 2], b3 = book[b + 3], b4 = book[b + 4], b5 = book[b + 5], b6 = book[b + 6], b7 = book[b + 7];
	bool upright = (bits & 1) != 0, back_ = (bits & 2) != 0, solid = (bits & 4) != 0, fixed_ = (bits & 8) != 0, along = (bits & 16) != 0, edge = (bits & 32) != 0, tinted = (bits & 128) != 0;
	float twice = (bits & 64) != 0 ? 2.0 : 1.0; bool foot = (bits & 256) != 0;
	// spread round the blow, set when the picture is born
	float tilt, turned;
	if (b2.x > 0.0 || b2.y > 0.0) { int gt = max(int(b2.x), 1), gu = max(int(b2.y), 1), i = int(pic.x) % (gt * gu); tilt = mix(b1.z, b1.x, (float(i / gu) + 0.5) / float(gt)); turned = mix(b1.w, b1.y, (float(i % gu) + 0.5) / float(gu)); }
	else { tilt = mix(b1.z, b1.x, chance(seed, 0u)); turned = mix(b1.w, b1.y, chance(seed, 1u)); }
	vec3 ct = vec3(cos(tilt), sin(tilt), 0.0), cu = vec3(cos(turned), sin(turned), 0.0);
	mat3 way = mat3(cu.x, cu.y, 0, -cu.y, cu.x, 0, 0, 0, 1) * mat3(1, 0, 0, 0, ct.x, ct.y, 0, -ct.y, ct.x); vec3 axis = vec3(0, 0, 1);
	vec3 t2 = track(b, 6, seed, max(pic.y - b7.x, 0.0)).xyz;
	if (t2 != vec3(0.0)) { mat3 spin = euler(vec3(t2.x, -t2.y, -t2.z)); way = spin * way; axis = spin[2]; }
	if (upright) { way = UP_FRAME * way; axis = UP_FRAME * axis; }
	else if (back_) { way = mat3(-1, 0, 0, 0, 1, 0, 0, 0, -1) * way; axis = vec3(0, 0, -1); }
	vec3 dir = way[2], normal = way[1]; float far_ = mix(b2.z, b2.w, chance(seed, 2u));
	// its place
	vec3 v = track(b, 3, seed, t).xyz, o = track(b, 5, seed, t).xyz, side = cross(normal, dir), down = inverse(here) * vec3(0.0, -0.5, 0.0);
	o = upright ? UP_FRAME * vec3(-o.x, o.y, o.z) : vec3(-o.x, o.y, back_ ? -o.z : o.z);
	vec3 at = (dir * (v.z + far_) + normal * v.y - side * v.x + o) * b0.z + mix(h5.xyz, h6.xyz, b6.z > 0.0 ? b6.z : b6.z < 0.0 ? chance(seed, 11u) : 0.0);
	if (b6.y > 0.0) at += normalize(dir + side * mix(-b5.y, b5.y, chance(seed, 6u)) + normal * mix(-b5.z, b5.z, chance(seed, 7u)) + heads[g + 7].xyz) * (b5.w + chance(seed, 8u) * b6.x) * 30.0 * t * b0.w + down * (9.8 * b5.x * t * t);
	float bend = track(b, 7, seed, t).x;
	if (bend != 0.0) { vec3 w = mix(dir, axis, clamp(bend, 0.0, 1.0)), ax = cross(dir, axis); if (length(ax) > 0.001 && length(w) > 0.001) { w = normalize(w); normal = turn(normal, normalize(ax), atan(length(cross(dir, w)), dot(dir, w))); dir = w; } }
	// size and colour
	vec3 s = track(b, 0, base, time - b7.x).xyz * track(b, 1, seed, t).xyz; s *= vec3(b0.x, b0.y, b0.x); if (b3.z > 0.0 && t < b3.z) s.xy *= t / b3.z;
	vec4 c = track(b, 4, seed, t) / 128.0; float high = 0.5 * s.y; s.xy *= twice; c.w *= h3.y;
	if (b3.x > 0.0) c.w *= min(t / b3.x, 1.0);
	if (b3.y > 0.0) c.w *= min((life - t) / b3.y, 1.0);
	vec3 r = track(b, 2, seed, t).xyz;
	mat3 own; vec3 mid;
	if (solid || fixed_) {
		own = mat3(-1, 0, 0, 0, 1, 0, 0, 0, 1) * euler(r); if (along) own = mat3(cross(normal, dir), normal, dir) * own;
		if (solid) own = mat3(own[0] * s.x, own[1] * s.y, own[2] * s.z); else if (along) own = mat3(own[0] * s.x, own[2] * s.y, own[1]); else own = mat3(own[0] * s.x, own[1] * s.y, own[2]);
		if (edge) at += own[1] * 0.5;
		own = here * own; mid = here * at + at0;
	} else {
		vec3 back = cam.back.xyz, up = cam.up.xyz; mid = here * at + at0;
		if (along) { vec3 d = normalize(here * dir), a = cross(d, normalize(cam.eye.xyz - mid)); if (length(a) > 0.001) { up = d; back = cross(normalize(a), d); } }
		else up = turn(up, back, r.z);
		if (foot) mid += up * high * h4.w;
		own = mat3(cross(up, back) * s.x * h4.w, up * s.y * h4.w, back);
	}
	int cols = int(b4.x), rows = int(b4.y), n = b3.w > 0.0 ? min(int(chance(seed, 3u) * float(rows * cols)), rows * cols - 1) : min(int(t / (b4.z > 0.01 ? b4.z : life) * float(rows * cols)), rows * cols - 1);
	if (solid) n = 0;
	q.x = vec4(own[0], h6.w); q.y = vec4(own[1], 0.0); q.z = vec4(own[2], 0.0); q.o = vec4(mid, 1.0);
	q.tint = vec4(min(c.rgb * (tinted ? h4.rgb : vec3(1.0)), vec3(1.992)), c.a); q.cell = vec4(float(n % cols) / float(cols), float(n / cols) / float(rows), 1.0 / float(cols), 1.0 / float(rows));
	to[me] = q;
}"
static func chance(seed_: int, which: int) -> float:
	var h := (seed_ * 747796405 + which * 2891336453 + 1) & 0xffffffff; h ^= h >> 16; h = h * 2246822507 & 0xffffffff; h ^= h >> 13; h = h * 3266489909 & 0xffffffff; h ^= h >> 16
	return float(h >> 8) / 16777216.0

## the fixed numbers of one part, 16 x 4 and then 3 x 4 for each key (value, chance, [its time, mode])
static func entry(l: Dictionary, p: Dictionary) -> PackedFloat32Array:
	var tx: Dictionary = p.tracks.texture[0]; var solid := int(p.get("shape", -1)) >= 0; var s: float = l.scale; var a: Array = p.get("attach", [0, 0, 0, 0])
	var w: Array = p["throw"] if p.get("throw") is Array else [0, 0, 0, 0, 0, 0]; var part_way := 0.0 if int(a[0]) != 3 else float(a[3]) if a[3] > 0.0 else -1.0
	var f := PackedFloat32Array([p.unit[0] * s, p.unit[1] * s, 0.1 * s, s,  p.angles[0], p.angles[1], p.angles[2], p.angles[3],  int(p.grid[0]), int(p.grid[1]), p.distance[0], p.distance[1],
		p.lives[2], p.lives[3], p.get("grow", 0.0), 1.0 if int(tx.value[2]) == 3 else 0.0,  1 if solid else int(tx.value[3]), 1 if solid else int(tx.value[4]), tx.time, 0,
		w[0], w[1], w[2], w[4],  w[5], 1.0 if p.get("throw") is Array else 0.0, part_way, 0,  p.delay, 0, 0, 0])
	var k := PackedFloat32Array()
	for n in TRACKS:
		var keys: Array = p.tracks[n]; var whole := 0.0
		if int(keys[-1].get("flag", 1)) == 0: for x in keys: whole += maxf(x.time, 1.0 / 30.0)      # starts over
		f.append_array([keys.size(), 16 + k.size() / 4, whole, 0])
		for x in keys:
			var c = x.get("spread"); if c == null: c = [0, 0, 0, 0]
			k.append_array([x.value[0], x.value[1], x.value[2], x.value[3], c[0], c[1], c[2], c[3], x.time, x.get("mode", 0) if n == "size" or n == "scale" else 9 if n == "color" and int(p.get("to", 1)) & 2 else 0, 0, 0])      # 9: the colour of a bending picture is a direction, so a chance for each of its numbers (draws 502 to 506 of ko_stage09)
	f.append_array(k); return f

## one track in script, as track() above: only for the order of the parts (track 1 of one picture for each part)
static func track(p: Dictionary, n: String, seed_: int, t: float) -> Vector4:
	var keys: Array = p.tracks[n]; var which := 16 + TRACKS.find(n) * 64
	if keys.size() == 1: return pick(keys[0], seed_, which, n)
	if int(keys[-1].get("flag", 1)) == 0:
		var whole := 0.0
		for x in keys: whole += maxf(x.time, 1.0 / 30.0)
		t = fposmod(t, whole)
	for i in keys.size() - 1:
		if t < keys[i].time: return pick(keys[i], seed_, which + i * 4, n).lerp(pick(keys[i + 1], seed_, which + i * 4 + 4, n), t / keys[i].time)
		t -= keys[i].time
	return pick(keys[-1], seed_, which + (keys.size() - 1) * 4, n)
static func pick(key: Dictionary, seed_: int, which: int, n: String) -> Vector4:
	var v = key.value; var s = key.get("spread"); var got := Vector4(v[0], v[1], v[2], v[3])
	if s != null and (s[0] != 0 or s[1] != 0 or s[2] != 0 or s[3] != 0):
		if s[0] == s[1] and s[1] == s[2] and s[0] != 0 and n != "apart": var r := chance(seed_, which) * float(s[0]); got += Vector4(r, r, r, s[3] * chance(seed_, which + 3))      # one chance for all three: greys, not colours
		else: got += Vector4(s[0] * chance(seed_, which), s[1] * chance(seed_, which + 1), s[2] * chance(seed_, which + 2), s[3] * chance(seed_, which + 3))
	if (n == "size" or n == "scale") and int(key.get("mode", 0)) == 2: got.y = got.x
	return got
