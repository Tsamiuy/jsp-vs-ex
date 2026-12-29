extends RefCounted
## The shapes of a stage and of its rocks, made from geometry.bin. On the graphics card every list of a shape (corners,
## places on the pictures, index) takes a block of 64 KB, however short it is, and a stage has thousands of short ones.
## So shapes that are the same share one, and small shapes do without an index.

const BLOCK := 65536
const WIDEST := 68   # bytes of a corner in the longest list: colour, two places, three times four numbers
const FLAGS := ((Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM0_SHIFT)
		| (Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM1_SHIFT)
		| (Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM2_SHIFT))

const PARTS := {"position": 3, "normal": 3, "tangent": 4, "color": 4, "uv0": 2, "uv1": 2, "uv2": 2, "uv3": 2,
		"binormal": 4, "color1": 4}   # numbers a corner

var made := {}   # what is in the file, and the material -> shape
var first := {}   # the same -> the entry in scene.json it was made from

## rec = the shape's entry in scene.json; shapes with another material are never shared, so it can be set on the shape
func shape(geo: PackedByteArray, rec: Dictionary, material: Material) -> ArrayMesh:
	var n := int(rec.count)
	var key := [n, int(rec.index_count), material.get_instance_id() if material else 0]
	for part: String in PARTS:
		key.append(hash(geo.slice(rec[part], rec[part] + 4 * PARTS[part] * n)) if rec.has(part) else -1)
	key.append(hash(geo.slice(rec.index, rec.index + 4 * int(rec.index_count))))
	if made.has(key) and same(geo, rec, first[key]):
		return made[key]
	var mesh := make(geo, rec)
	if material:
		mesh.surface_set_material(0, material)
	if not made.has(key):
		made[key] = mesh
		first[key] = rec
	return mesh

## two entries with the same numbers in the file; different ones can have the same hash
static func same(geo: PackedByteArray, a: Dictionary, b: Dictionary) -> bool:
	for part: String in PARTS:
		var size: int = 4 * PARTS[part] * int(a.count)
		if a.has(part) and a[part] != b[part] and geo.slice(a[part], a[part] + size) != geo.slice(b[part],
				b[part] + size):
			return false
	var many: int = 4 * int(a.index_count)
	return a.index == b.index or geo.slice(a.index, a.index + many) == geo.slice(b.index, b.index + many)

static func make(geo: PackedByteArray, rec: Dictionary) -> ArrayMesh:
	var n := int(rec.count)
	var index := geo.slice(rec.index, rec.index + 4 * int(rec.index_count)).to_int32_array()
	var a := []
	a.resize(Mesh.ARRAY_MAX)
	a[Mesh.ARRAY_VERTEX] = threes(numbers(geo, rec, "position"), n)
	if rec.has("normal"):
		a[Mesh.ARRAY_NORMAL] = threes(numbers(geo, rec, "normal"), n)
	if rec.has("tangent"):
		a[Mesh.ARRAY_TANGENT] = numbers(geo, rec, "tangent")
	if rec.has("color"):
		var f := numbers(geo, rec, "color")
		var c := PackedColorArray()
		c.resize(n)
		for i in n:
			c[i] = Color(f[4 * i], f[4 * i + 1], f[4 * i + 2], f[4 * i + 3])
		a[Mesh.ARRAY_COLOR] = c
	for s in 2:
		if rec.has("uv%d" % s):
			var f := numbers(geo, rec, "uv%d" % s)
			var v := PackedVector2Array()
			v.resize(n)
			for i in n:
				v[i] = Vector2(f[2 * i], f[2 * i + 1])
			a[Mesh.ARRAY_TEX_UV if s == 0 else Mesh.ARRAY_TEX_UV2] = v
	# the shaders take places 2 and 3 from CUSTOM0, the binormal from CUSTOM1, the second colour from CUSTOM2
	var c0 := PackedFloat32Array()
	c0.resize(4 * n)
	for s in [2, 3]:
		if rec.has("uv%d" % s):
			var f := numbers(geo, rec, "uv%d" % s)
			var at: int = 2 * (s - 2)
			for i in n:
				c0[4 * i + at] = f[2 * i]
				c0[4 * i + at + 1] = f[2 * i + 1]
	a[Mesh.ARRAY_CUSTOM0] = c0
	var c1 := PackedFloat32Array()
	if rec.has("binormal"):
		c1 = numbers(geo, rec, "binormal")
	else:
		c1.resize(4 * n)
	a[Mesh.ARRAY_CUSTOM1] = c1
	if rec.has("color1"):
		a[Mesh.ARRAY_CUSTOM2] = numbers(geo, rec, "color1")
	if index.size() * WIDEST <= BLOCK:
		for k in Mesh.ARRAY_INDEX:
			if a[k] != null:
				a[k] = in_order(a[k], index, a[k].size() / n)
	else:
		a[Mesh.ARRAY_INDEX] = index
	var m := ArrayMesh.new()
	m.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, a, [], {}, FLAGS)
	return m

static func numbers(geo: PackedByteArray, rec: Dictionary, part: String) -> PackedFloat32Array:
	return geo.slice(rec[part], rec[part] + 4 * PARTS[part] * int(rec.count)).to_float32_array()

static func threes(f: PackedFloat32Array, n: int) -> PackedVector3Array:
	var v := PackedVector3Array()
	v.resize(n)
	for i in n:
		v[i] = Vector3(f[3 * i], f[3 * i + 1], f[3 * i + 2])
	return v

## a list with one entry for every entry of the index; each = how many numbers belong to a corner
static func in_order(list: Variant, index: PackedInt32Array, each: int) -> Variant:
	if list is PackedVector3Array:
		var from: PackedVector3Array = list
		var to := PackedVector3Array()
		to.resize(index.size())
		for i in index.size():
			to[i] = from[index[i]]
		return to
	if list is PackedVector2Array:
		var from: PackedVector2Array = list
		var to := PackedVector2Array()
		to.resize(index.size())
		for i in index.size():
			to[i] = from[index[i]]
		return to
	if list is PackedColorArray:
		var from: PackedColorArray = list
		var to := PackedColorArray()
		to.resize(index.size())
		for i in index.size():
			to[i] = from[index[i]]
		return to
	var from: PackedFloat32Array = list
	var to := PackedFloat32Array()
	to.resize(each * index.size())
	if from.count(0.0) == from.size():
		return to
	for i in index.size():
		var a := each * i
		var b := each * index[i]
		for k in each:
			to[a + k] = from[b + k]
	return to
