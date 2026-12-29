extends CompositorEffect
## The game's sun and moon rays (Postprocess GodRays, func_005508A8), drawn into the main camera's picture on the
## graphics card.
## 1. the finished picture, only where something lies beyond the sun's distance (the sky), weaker the further it is from
## the sun's direction; 2. five smears towards the sun; 3. two soft blurs along the same line; 4. added to the picture.
## Small pictures of 320 x 180. Checked against a saved frame of the running game (stage 06, draws 469 to 477).
## The second kind, lens rays (Postprocess LensGodray, func_00556C60; stages 01 02 04 05 09): everything beyond the
## sun's distance in one colour, smeared three times over ten dots each, weaker with the distance to the sun and added.
## 01 and 09 have no power for that distance, so their rays are the same everywhere and faint.
## Drawn even when the sun is far outside the picture. Checked against saved frames of stages 01, 04 and 09.
## The camera's picture must hold screen colours (stage_view.gd mix_screen_colours()), before the glow is laid on top.
const SIZE := Vector2i(320, 180)
const CODE := "#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(set = 0, binding = 0) uniform sampler2D from;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 2, rgba16f) uniform restrict image2D to;
layout(push_constant, std430) uniform P {
	vec4 proj;
	vec4 sun;
	vec4 dir;
	vec4 smear;
	vec4 more;
	vec4 color;
} p;
void main() {
	ivec2 at = ivec2(gl_GlobalInvocationID.xy), size = imageSize(to);
	if (at.x >= size.x || at.y >= size.y) return;
	vec2 uv = (vec2(at) + 0.5) / vec2(size), line = p.smear.xy - uv;
	int step_no = int(p.dir.w);
	vec3 c = vec3(0.0);
	if (step_no == 0 || step_no == 4) {
		for (int i = 0; i < 16; i++) {
			vec2 q = uv + (vec2(i & 3, i >> 2) - 1.5) / 4.0 / vec2(size);
			vec2 n = vec2(q.x * 2.0 - 1.0, 1.0 - q.y * 2.0);
			float far = min(p.proj.w / (textureLod(depth, q, 0.0).r + p.proj.z),
							5000.0); // the depth picture is 1 near, 0 far
			vec3 away = vec3(n * far / p.proj.xy, -far) - p.sun.xyz;
			if (step_no == 4)
				c += dot(away, p.dir.xyz) >= 0.0
							 ? mix(p.color.rgb, clamp(textureLod(from, q, 0.0).rgb, 0.0, 1.0), p.color.a)
							 : vec3(0.0);
			else
				c += clamp(textureLod(from, q, 0.0).rgb, 0.0, 1.0) * clamp(dot(normalize(away), p.dir.xyz), 0.0, 1.0);
		}
		c /= 16.0;
	} else if (step_no == 1) {
		vec3 sum = vec3(0.0);
		float w = 1.0;
		for (int i = 1; i <= 4; i++) {
			w *= p.smear.w;
			sum += textureLod(from, uv + line * p.smear.z * 0.25 * float(i), 0.0).rgb * w;
		}
		c = min((textureLod(from, uv, 0.0).rgb + sum * p.more.x) * p.more.y, vec3(1.0));
	} else if (step_no == 2) {
		vec2 o = line / max(length(line), 0.0001) * p.more.z;
		c = textureLod(from, uv, 0.0).rgb + textureLod(from, uv + o * 1.5, 0.0).rgb +
			textureLod(from, uv - o * 1.5, 0.0).rgb;
		c = (c + textureLod(from, uv + o * 6.5, 0.0).rgb + textureLod(from, uv - o * 6.5, 0.0).rgb) / 5.0;
	} else if (step_no == 5) { // ten dots along the line to the sun, weights of a bell curve
		float all = 0.0;
		for (int i = 0; i < 10; i++) {
			float w = exp(-0.5 * float(i * i) / (p.smear.w * p.smear.w));
			all += w;
			c += textureLod(from, uv + line * p.smear.z * float(i), 0.0).rgb * w;
		}
		c *= p.more.y / all;
	} else if (step_no == 6) {
		c = min(textureLod(from, uv, 0.0).rgb * p.more.y *
						pow(max(length(line * vec2(p.more.z, 1.0)), 0.0001), -p.more.x),
				vec3(1.0));
	} else {
		vec4 old = imageLoad(to, at);
		imageStore(to, at, vec4(clamp(old.rgb, 0.0, 1.0) + textureLod(from, uv, 0.0).rgb * p.sun.w, old.a));
		return;
	}
	imageStore(to, at, vec4(c, 1.0));
}"
var info := {}   # "god_ray" or "lens_ray" of scene.json (look_params.py)
var sun := Vector3.ZERO
var rd: RenderingDevice
var shader: RID
var pipeline: RID
var sampler: RID
var plain: RID   # without smoothing, for the depth
var pics: Array[RID] = []

func _init(g: Dictionary = {}) -> void:
	info = g
	if g.has("sun"):
		sun = Vector3(g["sun"][0], g["sun"][1], g["sun"][2])
	effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
	access_resolved_color = true
	access_resolved_depth = true
	RenderingServer.call_on_render_thread(_make)

func _make() -> void:
	rd = RenderingServer.get_rendering_device()
	if rd == null:
		return
	var src := RDShaderSource.new()
	src.source_compute = CODE
	var code := rd.shader_compile_spirv_from_source(src)
	if code.compile_error_compute != "":
		push_error(code.compile_error_compute)
		return
	shader = rd.shader_create_from_spirv(code)
	pipeline = rd.compute_pipeline_create(shader)
	var s := RDSamplerState.new()
	s.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	s.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	sampler = rd.sampler_create(s)
	plain = rd.sampler_create(RDSamplerState.new())
	var f := RDTextureFormat.new()
	f.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	f.width = SIZE.x
	f.height = SIZE.y
	f.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_STORAGE_BIT
	for i in 2:
		pics.append(rd.texture_create(f, RDTextureView.new()))

func _notification(what: int) -> void:
	if what == NOTIFICATION_PREDELETE and rd != null:
		for r in [shader, sampler, plain] + pics:   # the pipeline goes with its shader
			if r.is_valid():
				rd.free_rid(r)

func _render_callback(_type: int, data: RenderData) -> void:
	if rd == null or pics.size() < 2:
		return
	var buffers := data.get_render_scene_buffers() as RenderSceneBuffersRD
	var scene := data.get_render_scene_data()
	if buffers == null or scene == null:
		return
	var size := buffers.get_internal_size()
	if size.x == 0 or size.y == 0:
		return
	var turn := scene.get_cam_transform()
	var pr := scene.get_cam_projection()   # already turned for the graphics card: y upside down, depth 1 near to 0 far
	pr.y.y = absf(pr.y.y)
	var v := turn.affine_inverse() * sun
	if v.z >= 0.0:
		return   # behind the camera
	var uv := Vector2(v.x * pr.x.x / -v.z * 0.5 + 0.5, 0.5 - v.y * pr.y.y / -v.z * 0.5)
	var way := turn.basis.inverse() * sun.normalized()
	var color := buffers.get_color_layer(0)
	var depth := buffers.get_depth_layer(0)
	if info.has("passes"):
		lens(pr, v, uv, color, depth, size)
		return
	var f0: float = info["fade"][0]
	var f1: float = info["fade"][1]
	# one factor for each edge of the picture, by the sun's distance to it in pictures: full up to f0, gone at f1 (with
	# the sun inside no edge is further than 1)
	var on := 1.0
	for a in [uv.x, uv.y, 1.0 - uv.x, 1.0 - uv.y]:
		on *= clampf((f1 - absf(a)) / (f1 - f0), 0.0, 1.0)
	if on <= 0.0:
		return
	var d: float = info["density"]
	var k: float = info["decay"]
	var run := func(no: int, from: RID, to: RID, area: Vector2i, density := 0.0, decay := 0.0, part := 0.0) -> void:
		_run(from, depth, to, area, [pr.x.x, pr.y.y, pr.z.z, pr.w.z, v.x, v.y, v.z, on, way.x, way.y, way.z, no,
				uv.x, uv.y, density, decay, info["weight"], info["exposure"], part, 0.0, 0.0, 0.0, 0.0, 0.0])
	run.call(0, color, pics[0], SIZE)
	var n := 0
	for q in [[pow(d, 3), k], [d * d, k * k], [d, k * k * k], [pow(d, 4), k * k * k], [pow(d, 5), k * k * k]]:
		run.call(1, pics[n], pics[1 - n], SIZE, q[0], q[1])
		n = 1 - n
	# the two blurs: the length of one step along the line to the sun, as a share of the picture
	for part in [1.0 / 720.0, 1.0 / 320.0]:
		run.call(2, pics[n], pics[1 - n], SIZE, 0.0, 0.0, part)
		n = 1 - n
	run.call(3, pics[n], color, size)

## the second kind
func lens(pr: Projection, v: Vector3, uv: Vector2, color: RID, depth: RID, size: Vector2i) -> void:
	# With a power the strength comes in a step of its own at the end. Without one the game has no such step: it takes
	# the strength in each of the three smears, and the same wherever the sun is.
	var even: bool = info["power"] == 0.0
	# weaker when the sun is far to the side; the game measures that in its picture space (near end of its camera: 0.5)
	var flat := Vector3(v.x * pr.x.x, v.y * pr.y.y, -v.z - 0.5)
	var side := 1.0 - flat.z / flat.length()
	var strength: float = info["strength"] * (1.0
			- pow(clampf((side - info["fade"][0]) / (info["fade"][1] - info["fade"][0] + 0.0000001), 0.0, 1.0),
			info["fade_power"]))
	if even:
		strength = info["strength"]
	if strength <= 0.0:
		return
	var way := v.normalized()
	var c: Array = info["color"]
	var run := func(no: int, from: RID, to: RID, area: Vector2i, step := 0.0) -> void:
		_run(from, depth, to, area, [pr.x.x, pr.y.y, pr.z.z, pr.w.z, v.x, v.y, v.z, 1.0, way.x, way.y, way.z, no,
				uv.x, uv.y, step, info["spread"], info["power"], 1.0 if no == 5 and not even else strength,
				pr.y.y / pr.x.x, 0.0, c[0], c[1], c[2], info["mix"]])
	run.call(4, color, pics[0], SIZE)
	run.call(5, pics[0], pics[1], SIZE, info["passes"][0] / 6480.0)
	run.call(5, pics[1], pics[0], SIZE, info["passes"][1] / 6480.0)
	run.call(5, pics[0], pics[1], SIZE, info["passes"][2] / 6480.0)
	if even:
		run.call(3, pics[1], color, size)
		return
	run.call(6, pics[1], pics[0], SIZE)
	run.call(3, pics[0], color, size)

## one step: reads from and the depth, writes to; numbers = the block P in CODE, step_no is its twelfth
func _run(from: RID, depth: RID, to: RID, area: Vector2i, numbers: Array) -> void:
	var set_ := [_picture(0, from), _picture(1, depth), RDUniform.new()]
	set_[2].uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	set_[2].binding = 2
	set_[2].add_id(to)
	var push := PackedFloat32Array(numbers).to_byte_array()
	var l := rd.compute_list_begin()
	rd.compute_list_bind_compute_pipeline(l, pipeline)
	rd.compute_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(shader, 0, set_), 0)
	rd.compute_list_set_push_constant(l, push, push.size())
	rd.compute_list_dispatch(l, (area.x + 7) / 8, (area.y + 7) / 8, 1)
	rd.compute_list_end()

func _picture(binding: int, tex: RID) -> RDUniform:
	var u := RDUniform.new()
	u.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	u.binding = binding
	u.add_id(sampler if binding == 0 else plain)
	u.add_id(tex)
	return u
