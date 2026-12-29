extends RefCounted
## The movement of the effect pictures, worked out on the graphics card. Three lists go in:
## - book = one entry for each part of the effect files, written once (entry() below): fixed numbers, then the keys of
## its tracks with their chances
## - heads = one entry of 8 x 4 numbers for each running part, every frame (effect.gd head())
## - pics = 4 numbers a picture: which one it is of its part, when it was born, how long it lives, its running number;
## with it who = the running part of each picture. After the last one again 4 numbers each: how far the picture lies
## from where its part is now (x, y, z), for those that stay where they were born
## Out comes the list fx_pass.gd draws from (96 bytes a picture). Everything by chance comes from chance(seed, which),
## so a picture needs no memory of its own. Offsets like +0x348 are those of the part in the effect file (efd.py).
const TRACKS := ["size", "scale", "rotation", "velocity", "color", "track1", "track2", "track17"]
# the ways a part can point (its +Z): ahead, back, to the sides, up, down, and up and down in the world. First the turn
# round, then the lean: up has its +Y pointing back, down has it pointing ahead
const FACES: Array[Basis] = [Basis(Vector3(1, 0, 0), Vector3(0, 1, 0), Vector3(0, 0, 1)),
		Basis(Vector3(-1, 0, 0), Vector3(0, 1, 0), Vector3(0, 0, -1)),
		Basis(Vector3(0, 0, 1), Vector3(0, 1, 0), Vector3(-1, 0, 0)),
		Basis(Vector3(0, 0, -1), Vector3(0, 1, 0), Vector3(1, 0, 0)),
		Basis(Vector3(1, 0, 0), Vector3(0, 0, -1), Vector3(0, 1, 0)),
		Basis(Vector3(1, 0, 0), Vector3(0, 0, 1), Vector3(0, -1, 0)),
		Basis(Vector3(1, 0, 0), Vector3(0, 0, -1), Vector3(0, 1, 0)),
		Basis(Vector3(1, 0, 0), Vector3(0, 0, 1), Vector3(0, -1, 0))]

const EVAL := "#version 450
layout(local_size_x = 64) in;
layout(set = 0, binding = 0, std430) restrict readonly buffer Book {
	vec4 book[];
};
layout(set = 0, binding = 1, std430) restrict readonly buffer Heads {
	vec4 heads[];
};
layout(set = 0, binding = 2, std430) restrict readonly buffer Pics {
	vec4 pics[];
};
layout(set = 0, binding = 3, std430) restrict readonly buffer Who {
	int who[];
};
struct Pic {
	vec4 x;
	vec4 y;
	vec4 z;
	vec4 o;
	vec4 tint;
	vec4 cell;
};
layout(set = 0, binding = 4, std430) restrict writeonly buffer To {
	Pic to[];
};
layout(push_constant, std430) uniform P {
	vec4 eye;
	vec4 up;
	vec4 back;
	ivec4 many;
} cam;
const mat3 UP = mat3(vec3(1, 0, 0), vec3(0, 0, -1), vec3(0, 1, 0));
const mat3 DOWN = mat3(vec3(1, 0, 0), vec3(0, 0, 1), vec3(0, -1, 0));
const mat3 FACES[8] = mat3[8](mat3(1.0), mat3(vec3(-1, 0, 0), vec3(0, 1, 0), vec3(0, 0, -1)),
							  mat3(vec3(0, 0, 1), vec3(0, 1, 0), vec3(-1, 0, 0)),
							  mat3(vec3(0, 0, -1), vec3(0, 1, 0), vec3(1, 0, 0)), UP, DOWN, UP, DOWN);

float chance(uint seed, uint which) {
	uint h = seed * 747796405u + which * 2891336453u + 1u;
	h ^= h >> 16;
	h *= 2246822507u;
	h ^= h >> 13;
	h *= 3266489909u;
	h ^= h >> 16;
	return float(h >> 8) / 16777216.0;
}
// a key's chance. Value 2 in its mode: size and scale = one number for all sides; velocity (n = 3) = from minus to plus
// the spread instead of from 0 up. Everything else has a chance from 0 up for each number
vec4 more(int k, uint seed, uint which, int n, bool solid) {
	vec4 s = book[k + 1];
	if (s == vec4(0.0)) return s;
	vec4 r = vec4(chance(seed, which), chance(seed, which + 1u), chance(seed, which + 2u), chance(seed, which + 3u));
	bool two = (int(book[k + 2].y) & 2) != 0;
	if (two && n == 3) return vec4(s.xyz * (2.0 * r.xyz - 1.0), 0.0);
	r *= s;
	if (two && n < 2) {
		r.y = r.x;
		if (solid) r.z = r.x;
	}
	return r;
}
// value 1 in the mode: the chance of the key before it still counts (only that one)
vec4 pick(int k, uint seed, uint which, int n, bool solid, bool later) {
	vec4 v = book[k];
	int mode = int(book[k + 2].y);
	if ((mode & 2) != 0 && n < 2) {
		v.y = v.x;
		if (solid) v.z = v.x;
	}
	v += more(k, seed, which, n, solid);
	if (later && (mode & 1) != 0) v += more(k - 3, seed, which - 4u, n, solid);
	return v;
}
vec4 track(int b, int n, uint seed, float t, bool solid) {
	vec4 a = book[b + 8 + n];
	int many = int(a.x), k = b + int(a.y);
	uint which = 16u + uint(n) * 64u;
	if (many == 1) return pick(k, seed, which, n, solid, false);
	t += 0.0001; // a time exactly on a key belongs to that key: else rounding picks one of the two (the flat bolts of
				 // distinctive_rendition_005 change every 1/30 s)
	if (a.z > 0.0) t -= a.z * floor(t / a.z);
	for (int i = 0; i < many; i++) {
		if (i == many - 1 && a.z == 0.0) break; // one that starts over runs from its last key to its first
		float len = max(book[k + i * 3 + 2].x * 30.0, 1.0), steps = ceil(len - 0.001) / 30.0;
		int j = i == many - 1 ? 0 : i + 1; // a key lasts whole steps, at least one
		if (t < steps)
			return mix(pick(k + i * 3, seed, which + uint(i) * 4u, n, solid, i > 0),
					   pick(k + j * 3, seed, which + uint(j) * 4u, n, solid, j > 0), min(t * 30.0 / len, 1.0));
		t -= steps;
	}
	return pick(k + (many - 1) * 3, seed, which + uint(many - 1) * 4u, n, solid, true);
}
// going out over so many seconds: whole steps, full strength in the first one with no more than that left
float out_(float t, float life, float over) {
	return over > 0.0 ? clamp(1.0 - max(t - ceil((life - over) * 30.0 - 0.001) / 30.0, 0.0) / over, 0.0, 1.0) : 1.0;
}
mat3 euler(vec3 r) {
	vec3 c = cos(r), s = sin(r);
	return mat3(c.y, 0, -s.y, 0, 1, 0, s.y, 0, c.y) * mat3(1, 0, 0, 0, c.x, s.x, 0, -s.x, c.x) *
		   mat3(c.z, s.z, 0, -s.z, c.z, 0, 0, 0, 1);
}
vec3 turn(vec3 v, vec3 a, float w) { return v * cos(w) + cross(a, v) * sin(w) + a * dot(a, v) * (1.0 - cos(w)); }
void main() {
	uint me = gl_GlobalInvocationID.x;
	if (me >= uint(cam.many.x)) return;
	Pic q;
	q.x = q.y = q.z = q.o = q.tint = vec4(0.0);
	q.cell = vec4(0, 0, 1, 1);
	q.o.w = 1.0;
	int g = who[me] * 8;
	vec4 pic = pics[me], h7 = heads[g + 7], h3 = heads[g + 3], h4 = heads[g + 4], h5 = heads[g + 5], h6 = heads[g + 6];
	float time = h3.x, t = time - pic.y, life = pic.z;
	if (!(t >= -0.0001 && t < life - 0.0001)) {
		to[me] = q;
		return;
	}
	int b = int(h3.z), bits = int(h3.w);
	bool ribbon = (bits & 16384) != 0;
	t = ribbon ? h7.w : max(t, 0.0);
	uint base = uint(h5.w), seed = base * 65599u + uint(pic.x) + 1u;
	mat3 here = transpose(mat3(heads[g].xyz, heads[g + 1].xyz, heads[g + 2].xyz));
	vec3 at0 = vec3(heads[g].w, heads[g + 1].w, heads[g + 2].w);
	vec4 b0 = book[b], b1 = book[b + 1], b2 = book[b + 2], b3 = book[b + 3], b4 = book[b + 4], b5 = book[b + 5],
		 b6 = book[b + 6], b7 = book[b + 7];
	if ((bits & 131072) != 0) b7.x += 1.0 / 30.0; // held by a hit: it began a step later
	mat3 face = FACES[(bits >> 10) & 7];
	bool solid = (bits & 4) != 0, fixed_ = (bits & 8) != 0,
		 along = (bits & 16) != 0, tinted = (bits & 128) != 0;
	float twice = (bits & 64) != 0 ? 2.0 : 1.0;
	bool chain = (bits & 8192) != 0;
	at0 += pics[uint(cam.many.x) + me].xyz; // from where the part is now to where this picture was left
	vec4 hold = book[b + 18]; // where a picture is held (side, up; 0 = its middle), how it lies
	// spread round the blow, set when the picture is born: with 2 steps or more each picture has its own step (the tilt
	// counts first) and lies in it by chance, over the part of the step that the effect gives (0 = always at its start);
	// with 1 step it is the first angle, without steps straight ahead
	int gt = max(int(b2.x), 1), gu = max(int(b2.y), 1), i = int(pic.x);
	float tilt = b2.x < 1.0 ? 0.0 : b2.x < 2.0 ? b1.x
											  : mix(b1.x, b1.z, (float(i % gt) + b2.z * chance(seed, 0u)) / b2.x);
	float turned = b2.y < 1.0 ? 0.0 : b2.y < 2.0 ? b1.y
												: mix(b1.y, b1.w, (float(i / gt % gu) + b2.w * chance(seed, 1u)) / b2.y);
	// our x is the other way round than the game's, so a turn round z counts backwards (as spin below)
	vec3 ct = vec3(cos(tilt), sin(tilt), 0.0), cu = vec3(cos(turned), -sin(turned), 0.0);
	mat3 way = mat3(cu.x, cu.y, 0, -cu.y, cu.x, 0, 0, 0, 1) * mat3(1, 0, 0, 0, ct.x, ct.y, 0, -ct.y, ct.x);
	vec3 axis = vec3(0, 0, 1);
	mat3 born = mat3(1.0); // the turn a picture is born with
	// like its offset it is taken in the step the picture is made in, not in the later one it may show in
	vec3 t2 = track(b, 6, seed, max(pic.w - b7.x, 0.0), solid).xyz;
	if (t2 != vec3(0.0)) {
		born = euler(vec3(t2.x, -t2.y, -t2.z));
		axis = born[2];
	}
	// the turn it starts with goes round the effect, after the way the part points (the sparks of an explosion). For a
	// part that points by the world that order is not known, it keeps the other one
	if (((bits >> 10) & 7) < 6) {
		way = born * (face * way);
		axis = born * face[2];
	} else {
		way = face * (born * way);
		axis = face * axis;
	}
	vec3 dir = way[2], normal = way[1];
	// its place
	vec3 v = track(b, 3, seed, t, solid).xyz, side = cross(normal, dir);
	// the offset of the part: on the part's clock, one for all its pictures, or each keeps the one it was born with (a
	// row of pictures that runs away from a blow)
	bool keeps = (bits & 32768) != 0;
	// a part's own offset and size run a step before the age of its pictures
	float now = time + ((bits & 262144) != 0 ? 1.0 / 30.0 : 0.0);
	vec3 o = track(b, 5, keeps || ribbon ? seed : base, ribbon ? t : max((keeps ? pic.w : now) - b7.x, 0.0), solid).xyz;
	// where it is born, within a box by chance
	o.xyz += book[b + 16].xyz + book[b + 17].xyz * (2.0 * vec3(chance(seed, 12u), chance(seed, 13u), chance(seed, 14u)) - 1.0);
	o = face * vec3(-o.x, o.y, o.z);
	if (book[b + 19].w > 0.0) v = vec3(0.0);
	vec3 at = (dir * v.z + normal * v.y - side * v.x + o) * b0.z + mix(h5.xyz, h6.xyz,
																				b6.z > 0.0	 ? b6.z
																				: b6.z < 0.0 ? chance(seed, 11u)
																							 : 0.0);
	vec4 b19 = book[b + 19];
	if (b19.w > 0.0) {
		// flying: the game moves a picture once in the step it is born in, so it is a step further than it is old. Its
		// speed changes by the same amount in every step; one of kind 6 slows down to a stop and never turns back
		vec4 b20 = book[b + 20], b21 = book[b + 21];
		vec3 to_ = b19.xyz + b20.xyz * (2.0 * vec3(chance(seed, 6u), chance(seed, 7u), chance(seed, 10u)) - 1.0);
		to_ = here * (face * vec3(-to_.x, to_.y, to_.z));
		float n = t * 30.0 + 1.0, speed = b20.w + chance(seed, 8u) * b21.x, more = b21.y + chance(seed, 9u) * b21.z,
			  m = n;
		if (b19.w > 1.5) {
			speed = min(speed, 9.8);
			if (more < 0.0) m = min(n, floor(speed / -more));
		}
		vec3 far = book[b + 22].xyz * (0.5 * n * (n + 1.0));
		if (dot(to_, to_) > 0.0) far += normalize(to_) * (speed * m + 0.5 * more * m * (m + 1.0));
		at += inverse(here) * far;
	}
	float bend = track(b, 7, seed, t, solid).x;
	if (bend != 0.0) {
		vec3 w = mix(dir, axis, clamp(bend, 0.0, 1.0)), ax = cross(dir, axis);
		if (length(ax) > 0.001 && length(w) > 0.001) {
			w = normalize(w);
			normal = turn(normal, normalize(ax), atan(length(cross(dir, w)), dot(dir, w)));
			dir = w;
		}
	}
	// size and colour
	vec4 g4 = vec4(b3.xyz, b4.w);
	if (b7.w > 0.0)
		g4 = mix(min(g4, vec4(life)), vec4(life),
				 lessThan(g4, vec4(0.0))); // fading in, out, shrinking, growing: not longer than the picture lives,
										   // below 0 = as long as it lives
	vec3 s = track(b, 0, base, max((ribbon ? pic.y + t : (bits & 512) != 0 ? pic.w : now) - b7.x, 0.0), solid).xyz *
			 track(b, 1, seed, t, solid).xyz;
	s *= vec3(b0.x, b0.y, b0.x);
	// a ribbon grows wider as a whole, on the clock of its part, and is half as wide as a picture of that size
	if (ribbon) {
		s *= 0.5 * (g4.w > 0.0 ? clamp((time - b7.x) / g4.w, 0.0, 1.0) : 1.0);
		g4 = vec4(0.0);
	}
	if (g4.w > 0.0) s *= min(t / g4.w, 1.0);
	s *= out_(t, life, g4.z); // grows in over +0x348 seconds, shrinks away over +0x34C
	vec4 c = track(b, 4, seed, t, solid) / 128.0;
	s.xy *= twice;
	c.w *= h3.y;
	if (g4.x > 0.0) c.w *= min(t / g4.x, 1.0);
	c.w *= out_(t, life, g4.y);
	vec3 r = track(b, 2, seed, t, solid).xyz;
	mat3 own;
	vec3 mid;
	if (ribbon) { // a piece of it, from one point (h5) to the next (h6)
		vec3 side_ = here * (face * (born * euler(r))[h7.z > 0.5 ? 1 : 0]);
		own = mat3(side_ * s.x * (h7.z > 0.5 ? 1.0 : -1.0), h6.xyz - h5.xyz, cam.back.xyz);
		mid = (h5.xyz + h6.xyz) * 0.5;
	} else if (solid || fixed_) {
		own = mat3(-1, 0, 0, 0, 1, 0, 0, 0, 1) * euler(r);
		if (along)
			own = mat3(cross(normal, dir), normal, dir) * own;
		else if (solid && !fixed_)
			own = born * own; // such shapes keep the turn they were born with (trails round a globe)
		else if (solid)
			own = face * (born * own); // the way the part points: up, down, back, after the turn it starts with
		if ((bits & 65536) != 0) { // as long as the way to the effect's second place, whatever its own length says
			s.z = length(h7.xyz);
			if (s.z < 0.001) {
				to[me] = q;
				return;
			}
		}
		if (solid)
			own = mat3(own[0] * s.x, own[1] * s.y, own[2] * s.z);
		else if (along)
			own = mat3(own[0] * s.x, own[2] * s.y, own[1]);
		else {
			// a flat picture lies in its own way: the turn it starts with, its two angles and how far it bends
			own = mat3(cross(normal, dir), normal, dir) * mat3(own[0] * s.x, own[1] * s.y, own[2]);
			// without any of them one that looks up or down has its head towards the effect's front, not its back
			if (((bits >> 10) & 7) >= 4 && tilt == 0.0 && turned == 0.0 && t2 == vec3(0.0) && bend == 0.0)
				own = mat3(-own[0], -own[1], own[2]);
		}
		if (!solid) at += (own[0] * hold.x + own[1] * hold.y);
		own = here * own;
		mid = here * at + at0;
	} else {
		vec3 back = cam.back.xyz, up = cam.up.xyz;
		mid = here * at + at0;
		if (along) {
			// its own turn tilts that way. One that looks straight up or down has its head towards the effect's front
			vec3 lean = euler(r)[2], n_ = normal;
			if (((bits >> 10) & 7) >= 4 && tilt == 0.0 && turned == 0.0 && bend == 0.0 && abs(dir.y) > 0.999)
				n_ = -n_;
			vec3 d = mat3(cross(n_, dir), n_, dir) * vec3(-lean.x, lean.y, lean.z);
			d = normalize(here * d);
			vec3 a = cross(d, normalize(cam.eye.xyz - mid));
			if (length(a) > 0.001) {
				up = d;
				back = cross(normalize(a), d);
			}
		} else
			up = turn(up, back, r.z);
		if (chain) { // a beam: its pictures lie end to end from one place to the other
			vec3 way_ = here * -h7.xyz;
			float len = length(way_), nth = mod(pic.x, h7.w);
			if (len < 0.001) {
				to[me] = q;
				return;
			}
			up = way_ / len;
			vec3 a = cross(up, normalize(cam.eye.xyz - mid));
			back = length(a) > 0.001 ? cross(normalize(a), up) : back;
			mid -= way_ * (1.0 - (nth + 0.5) / h7.w);
			s.y = len / h7.w / h4.w;
		}
		mid += (cross(up, back) * s.x * hold.x + up * s.y * hold.y) * h4.w;
		own = mat3(cross(up, back) * s.x * h4.w, up * s.y * h4.w, back);
	}
	int cols = int(b4.x), rows = int(b4.y),
		n = int(b6.w);
	bool mirrored = false;
	float film = t / (abs(b4.z) > 0.01 ? abs(b4.z) : life);
	if (b4.z < -0.01) film = fract(film + 0.0001); // starts over
	int drawn = int(h6.w) >> 8; // the cell the game has drawn, + 1 (the word of the big letters at a hit)
	n = drawn > 0 ? drawn - 1 : n + (b3.w > 0.0 ? int(chance(seed, 3u) * b3.w) : int(film * float(rows * cols)));
	if (chain && b5.w > 0.0) { // its two ends and what lies between have cells of their own
		float nth = mod(pic.x, h7.w);
		int which = nth < 0.5 ? 0 : nth > h7.w - 1.5 ? 2 : 1;
		n = int(b5[which]);
		mirrored = ((int(b5.w) >> (which + 1)) & 1) != 0;
	}
	n = min(n, rows * cols - 1);
	if (solid) n = 0;
	// how the picture lies: 1, 2, 3 that many quarter turns, 4 left and right changed, 5 on its head; below 0 = 0 or 4
	// by chance. The first quarter turn is made by the drawing, the rest here
	int lies = hold.z < 0.0 ? (chance(seed, 15u) < 0.5 ? 4 : 0) : int(hold.z);
	bool headlong = lies == 2 || lies == 3 || lies == 5;
	if (lies >= 2 && lies <= 4) mirrored = true;
	q.x = vec4(own[0], h6.w);
	q.y = vec4(own[1], 0.0);
	q.z = vec4(own[2], 0.0);
	q.o = vec4(mid, 1.0);
	q.tint = vec4(min(c.rgb * (tinted ? h4.rgb : vec3(1.0)), vec3(1.992)), c.a);
	// the game keeps colour and strength of a flat picture as whole numbers, rounded down (128 = 1): of hundreds of faint
	// pictures on top of each other many count as nothing
	if (!solid) q.tint = floor(q.tint * 128.0 + 0.01) / 128.0;
	q.cell = vec4(float(n % cols) / float(cols), float(n / cols) / float(rows), 1.0 / float(cols), 1.0 / float(rows));
	if (mirrored) q.cell.xz = vec2(q.cell.x + q.cell.z, -q.cell.z);
	if (headlong) q.cell.yw = vec2(q.cell.y + q.cell.w, -q.cell.w);
	if (ribbon) q.cell.yw = vec2(q.cell.y + q.cell.w * h7.x, q.cell.w * h7.y); // its part of the whole picture
	if (solid) q.cell.xy += fract(b7.yz * time); // the picture on a 3D shape wanders
	to[me] = q;
}"

static func chance(seed_: int, which: int) -> float:
	var h := (seed_ * 747796405 + which * 2891336453 + 1) & 0xffffffff
	h ^= h >> 16
	h = h * 2246822507 & 0xffffffff
	h ^= h >> 13
	h = h * 3266489909 & 0xffffffff
	h ^= h >> 16
	return float(h >> 8) / 16777216.0

## the fixed numbers of one part, 23 x 4 and then 3 x 4 for each key (value, chance, [its time, mode]). The 23, b0 to b7
## in the program above and then one for each track:
## b0 size of a picture, unit of places, scale; b1 the angles it may leave at; b2 the grid they are shared out on and
## how far from the middle; b3 fading in, out, shrinking, how many cells one is picked from by chance (1 = always the
## first, 0 = a film); b4 columns, rows, seconds a round of the cells takes (below 0 = starts over), growing; b5 only
## for a beam, the cells of its start, middle and end and 1 + 2, 4, 8 for those mirrored; b6.z how far between its two
## points (below
## 0 = by chance); b6.w the first cell; b7 delay, wander of the picture, 1 = comes and goes within its life; tracks:
## number of keys, where they begin, length in seconds when it starts over (else
## 0); then the place a picture is born at (side, up, ahead) and how far from there by chance; then where a picture is
## held (side and up, in its own lengths; 0 = its middle) and how it lies; the last 4 how it flies
static func entry(l: Dictionary, p: Dictionary) -> PackedFloat32Array:
	var tx: Dictionary = p.tracks.texture[0]
	var solid := int(p.get("shape", -1)) >= 0
	var s: float = l.scale
	var a: Array = p.get("attach", [0, 0, 0, 0])
	var drift: Array = p.get("drift", [0.0, 0.0])   # how far the picture on a 3D shape wanders in a second
	var w := [0, 0, 0, 0]
	var part_way := 0.0 if int(a[0]) != 3 and int(a[0]) != 5 else float(a[3]) if a[3] > 0.0 else -1.0
	# the picture's key: a cell by chance among value 2 and the ones before it, or (mode 1) always the same one
	var cells := 1.0 + float(tx.value[2]) if int(tx.value[2]) > 0 else 1.0 if int(tx.get("mode", 0)) & 1 else 0.0
	if is_beam(p) and p.tracks.texture.size() == 3:
		var ends := 1
		for i in 3:
			var k3: Dictionary = p.tracks.texture[i]
			w[[0, 1, 2][i]] = first_cell(k3)
			if int(k3.value[1]) & 0x20000:
				ends |= 2 << i
		w[3] = ends
	# "distance" in the files is no distance: how much of its own step round the blow a picture may wander (tilt, turn)
	var f := PackedFloat32Array([(0.1 if solid else float(p.unit[0])) * s, (0.1 if solid else float(p.unit[1])) * s, 0.1 * s, s,  p.angles[0], p.angles[1], p.angles[2], p.angles[3],  int(p.grid[0]), int(p.grid[1]), p.distance[0], p.distance[1],
		p.lives[2], p.lives[3], p.get("shrink", 0.0), cells,  1 if solid else int(tx.value[3]), 1 if solid else int(tx.value[4]), -tx.time if int(tx.get("flag", 1)) == 0 else tx.time, p.get("swell", 0.0),
		w[0], w[1], w[2], w[3],  0, 0, part_way, first_cell(tx),  begins(p), drift[0], drift[1], 1.0 if own_length(p) else 0.0])
	var k := PackedFloat32Array()
	for n in TRACKS:
		var keys: Array = p.tracks[n]
		var whole := 0.0
		# starts over
		if int(keys[-1].get("flag", 1)) == 0:
			for x in keys:
				whole += steps(x)
		f.append_array([keys.size(), 23 + k.size() / 4, whole, 0])
		for x in keys:
			var c = x.get("spread")
			if c == null:
				c = [0, 0, 0, 0]
			k.append_array([x.value[0], x.value[1], x.value[2], x.value[3], c[0], c[1], c[2], c[3], x.time,
					x.get("mode", 0), 0, 0])
	var o: Array = p.born if p.get("born") is Array else [0, 0, 0, 0, 0, 0]
	f.append_array([o[0], o[1], o[2], 0, o[3], o[4], o[5], 0])
	# held at its middle, at its upper end, at its lower end or where the file says
	var at: Array = p.pivot if p.get("pivot") is Array else [0.0, 0.0]
	var hold: Array = [[0.0, 0.0], [0.0, -0.5], [0.0, 0.5],
			[at[0] * 0.5, at[1] * -0.5]][clampi(int(p.get("anchor", 0)), 0, 3)]
	# a beam's three keys have their own (see above)
	var lies := 0 if solid or is_beam(p) else -1 if int(tx.get("mode", 0)) & 2 else int(tx.value[1]) >> 16
	f.append_array([hold[0], hold[1], lies, 0])
	# how it flies: direction and 1 = kind 5, 2 = kind 6; chance to each side and speed; more speed by chance, what it
	# gains a step and more by chance; the pull (our x is the other way round)
	var y: Array = p.flight if p.get("flight") is Array else []
	if y.is_empty():
		y = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
	f.append_array([y[0], y[1], y[2], int(p.flags) - 4 if p.get("flight") is Array else 0, y[3], y[4], y[5], y[6],
			y[7], y[8], y[9], 0, -y[10], y[11], y[12], 0])
	f.append_array(k)
	return f

## the cell of its picture a key starts with
static func first_cell(key: Dictionary) -> int:
	return int(key.value[5]) if key.value.size() > 5 else 0

## a beam: flag 1 of a picture that lies along its way
static func is_beam(p: Dictionary) -> bool:
	return int(p.flags) == 1 and int(p.get("plane", 0)) == 1 and int(p.get("shape", -1)) < 0

## In each step the game sets the pictures of a part to the place the effect has now, unless value 2 of the word at
## +0x310 is set or they fly (byte +0x319 is 5, 6 or 7): those stay in the world where they were born
static func left_behind(p: Dictionary) -> bool:
	return (int(p.facing) & 2 != 0 or int(p.flags) in [5, 6, 7]) and not is_beam(p) and ribbon(p) <= 0.0

## a ribbon (kind 2, flat): how long its points stay, 0 = none. The file's own life of its pictures, which the game sets
## to nothing for the pictures themselves
static func ribbon(p: Dictionary) -> float:
	if int(p.flags) != 2 or int(p.get("shape", -1)) >= 0 or not p.has("ribbon"):
		return 0.0
	var life: float = p.ribbon
	if int(p.facing) & 1 == 0:
		life += maxf(p.lives[2], p.get("swell", 0.0)) + maxf(p.lives[3], p.get("shrink", 0.0))
	return life if life > 0.0 else INF

## a picture whose lengths for coming and going count within its life; the others live longer by them
static func own_length(p: Dictionary) -> bool:
	return int(p.facing) & 1 != 0 and p.lives[0] + p.lives[1] > 0.0

## when a part begins: in a whole step of 1/30 s, and its tracks count from there, not from the delay in the file
static func begins(p: Dictionary) -> float:
	return ceilf(float(p.delay) * 30.0 - 0.01) / 30.0

static func steps(key: Dictionary) -> float:
	return ceilf(maxf(float(key.time) * 30.0, 1.0) - 0.001) / 30.0

## one track in script, as track() above: only for the order of the parts (track 1 of one picture for each part)
static func track(p: Dictionary, n: String, seed_: int, t: float) -> Vector4:
	var keys: Array = p.tracks[n]
	var which := 16 + TRACKS.find(n) * 64
	var solid := int(p.get("shape", -1)) >= 0
	var many := keys.size()
	if many == 1:
		return pick(keys, 0, seed_, which, n, solid)
	t += 0.0001
	var over := int(keys[-1].get("flag", 1)) == 0
	if over:
		var whole := 0.0
		for x in keys:
			whole += steps(x)
		t = fposmod(t, whole)
	for i in many:
		if i == many - 1 and not over:
			break
		var j := 0 if i == many - 1 else i + 1
		var len_ := maxf(float(keys[i].time) * 30.0, 1.0)
		var last := steps(keys[i])
		if t < last:
			return pick(keys, i, seed_, which + i * 4, n, solid).lerp(pick(keys, j, seed_, which + j * 4, n, solid),
					minf(t * 30.0 / len_, 1.0))
		t -= last
	return pick(keys, many - 1, seed_, which + (many - 1) * 4, n, solid)

static func more(key: Dictionary, seed_: int, which: int, n: String, solid: bool) -> Vector4:
	var s = key.get("spread")
	if s == null or (s[0] == 0 and s[1] == 0 and s[2] == 0 and s[3] == 0):
		return Vector4.ZERO
	var r := Vector4(chance(seed_, which), chance(seed_, which + 1), chance(seed_, which + 2), chance(seed_, which + 3))
	var two := int(key.get("mode", 0)) & 2 != 0
	if two and n == "velocity":
		return Vector4(s[0] * (2.0 * r.x - 1.0), s[1] * (2.0 * r.y - 1.0), s[2] * (2.0 * r.z - 1.0), 0.0)
	r = Vector4(r.x * s[0], r.y * s[1], r.z * s[2], r.w * s[3])
	if two and (n == "size" or n == "scale"):
		r.y = r.x
		if solid:
			r.z = r.x
	return r

static func pick(keys: Array, i: int, seed_: int, which: int, n: String, solid: bool) -> Vector4:
	var v = keys[i].value
	var got := Vector4(v[0], v[1], v[2], v[3])
	var mode := int(keys[i].get("mode", 0))
	if mode & 2 and (n == "size" or n == "scale"):
		got.y = got.x
		if solid:
			got.z = got.x
	got += more(keys[i], seed_, which, n, solid)
	if i > 0 and mode & 1:
		got += more(keys[i - 1], seed_, which - 4, n, solid)
	return got
