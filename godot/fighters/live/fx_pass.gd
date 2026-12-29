extends CompositorEffect
## The game's own way to draw its effects, on the graphics card in one go:
## 1. All pictures, in the order live_fx.gd gives them, into a buffer with 8 bits a colour, middle grey = nothing. The
## game's own has 640 x 360, half its picture each way; here it is half of ours, or with FX_FULL (on unless it is 0) as
## big as ours. Every added picture is cut at white and every subtracted one at black before the next comes, which is
## where the colours of Goku's change come from (white less orange = blue-green). The strength in the buffer says how
## much of the 3D picture is left.
## 2. The glowing ones also into a glow buffer.
## 3. The bending ones into a bending buffer.
## 4. Laid over: picture x strength + (buffer - 0.5) x 2 + glow, read a little aside where something bends.
## One list for all pictures (96 bytes each), one draw per change of texture: no scene nodes. The camera's picture must
## hold screen colours.
const PIC := 96
const VERT := "#version 450
struct Pic {
	vec4 x;
	vec4 y;
	vec4 z;
	vec4 o;
	vec4 tint;
	vec4 cell;
};
layout(set = 1, binding = 0, std430) restrict readonly buffer Pics {
	Pic pic[];
};
layout(set = 2, binding = 0, std430) restrict readonly buffer Shape {
	float shape[];
};
layout(push_constant, std430) uniform P {
	mat4 view;
	ivec4 how;
} p; // how: first picture, 1 = a 3D shape, target 0 colour 1 glow 2 bending, blend
// from bit 4 on: the width of the buffer (target), the looks a side for a cut-out (blend)
layout(location = 0) out vec2 uv;
layout(location = 1) flat out vec4 tint;
layout(location = 2) flat out vec4 cell;
layout(location = 3) flat out int flags;
void main() {
	Pic q = pic[p.how.x + gl_InstanceIndex];
	vec3 v;
	if (p.how.y == 1) {
		int i = gl_VertexIndex * 5;
		v = vec3(shape[i], shape[i + 1], shape[i + 2]);
		uv = vec2(shape[i + 3], shape[i + 4]);
	} else {
		uv = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1))[gl_VertexIndex];
		v = vec3(uv.x - 0.5, 0.5 - uv.y, 0.0);
	}
	tint = q.tint;
	cell = q.cell;
	flags = int(q.x.w);
	gl_Position = p.view * vec4(q.x.xyz * v.x + q.y.xyz * v.y + q.z.xyz * v.z + q.o.xyz, 1.0);
	// a corner behind the camera (w below 0) keeps its depth: else nearly the whole picture is cut away
	if (gl_Position.w > 0.0) gl_Position.z = clamp(gl_Position.z, 0.0, gl_Position.w);
	if ((flags & 4) != 0) gl_Position.z = gl_Position.w; // in front of all cut-outs
}"
const VERSION := "#version 450
"
const FRAG_HEAD := "layout(set = 0, binding = 0) uniform sampler2D tex;
layout(set = 1, binding = 1) uniform sampler2D depth;
layout(push_constant, std430) uniform P {
	mat4 view;
	ivec4 how;
} p;
int target = p.how.z & 15, blend = p.how.w & 15;
layout(location = 0) in vec2 uv;
layout(location = 1) flat in vec4 tint;
layout(location = 2) flat in vec4 cell;
layout(location = 3) flat in int flags;
layout(location = 0) out vec4 o;
vec4 look(vec2 on) {
	vec2 at = on;
	if ((flags & 1) != 0) {
		vec2 q = on * 2.0, f = fract(q);
		at = q.x < 1.0 ? (q.y < 1.0 ? f : vec2(1.0 - f.y, f.x)) : (q.y < 1.0 ? vec2(f.y, 1.0 - f.x) : 1.0 - f);
	}
	if ((flags & 16) != 0) at = 1.0 - abs(on * 2.0 - 1.0);
	if ((flags & 2) != 0) at = vec2(1.0 - at.y, at.x);
	return texture(tex, cell.xy + at * cell.zw);
}
void main() {
	vec2 wide = dFdx(uv), high = dFdy(uv);
	vec4 t = look(uv);"

const SOFT := "	float fade = 1.0;
	if ((flags & 4) == 0) {
		ivec2 px = min(ivec2(gl_FragCoord.xy), textureSize(depth, 0) - ivec2(1));
		float sd = texelFetch(depth, px, 0).r;
		float z = gl_FragCoord.z;
		if (z < sd) discard;
		if (target < 2 && blend < 2 && sd > 0.0 && sd < 1.0 && z > 0.0) {
			fade = clamp((z / max(sd, 1e-7) - 1.0) / 0.03, 0.0, 1.0);
		}
	}
	vec3 c = clamp(t.rgb * tint.rgb, 0.0, 1.0);
	float a = clamp(t.a * tint.a, 0.0, 1.0) * fade;"

const HARD := "	if ((flags & 4) == 0 &&
		gl_FragCoord.z <
			texelFetch(depth, ivec2(gl_FragCoord.xy * float(textureSize(depth, 0).x) / float(p.how.z >> 4)), 0).r)
		discard;
	vec3 c = clamp(t.rgb * tint.rgb, 0.0, 1.0);
	float a = clamp(t.a * tint.a, 0.0, 1.0);"

const FRAG_END := "	if (blend == 3 && target < 2) {
		// a cut-out: there or not. In a small buffer it is looked at up to 16 times within the dot, as thin lines (hairs)
		// would else fall between the dots
		vec4 sum = vec4(0.0);
		int side = p.how.w >> 4;
		for (int i = 0; i < side * side; i++) {
			vec2 on = uv + (wide * (float(i % side) + 0.5) + high * (float(i / side) + 0.5)) / float(side) - 0.5 * (wide + high);
			// the picture on a 3D shape goes on beyond its edge
			t = look((flags & 8) != 0 ? on : clamp(on, 0.0, 1.0)) * tint;
			t = clamp(t, 0.0, 1.0);
			// the game's graphics chip also leaves out what has no strength at all, however bright it is
			if (t.a > 0.0 && dot(t.rgb, vec3(0.299, 0.587, 0.114)) + t.a >= 1.0) sum += vec4(t.rgb, 1.0);
		}
		if (sum.a < 0.5) discard;
		c = sum.rgb / sum.a;
		o = vec4(target == 1 ? c : c * 0.5 + 0.5, sum.a / float(side * side));
		return;
	}
	if (a <= 0.0) discard;
	if (target > 0)
		o = vec4(c, a);
	else if (blend == 0)
		o = vec4(p.how.y == 1 ? c : c * 0.5 + 0.5, a); // the game leaves the half and the middle grey out for 3D shapes
	else
		o = vec4(c * ((flags & 8) != 0 ? 1.0 : 0.5), a);
}"
const LAY_HEAD := "layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D a;
layout(set = 0, binding = 1) uniform sampler2D b;
layout(set = 0, binding = 2) uniform sampler2D c;
layout(set = 0, binding = 3, rgba16f) uniform restrict image2D to;
layout(push_constant, std430) uniform P { ivec4 how; }
p;
void main() {
	ivec2 at = ivec2(gl_GlobalInvocationID.xy), size = imageSize(to);
	if (at.x >= size.x || at.y >= size.y) return;
	vec2 uv = (vec2(at) + 0.5) / vec2(size);
	vec3 o = vec3(0.0);
	if (p.how.x == 0) { // what is bright enough to glow: each dot by itself, then four to one
		for (int i = 0; i < 4; i++) {
			vec3 k = texelFetch(a, at * 2 + ivec2(i & 1, i >> 1), 0).rgb;
			if (dot(k, vec3(0.29907, 0.58691, 0.11401)) >= 0.45) o += k * 0.25;
		}
		imageStore(to, at, vec4(o, 1.0));
		return;
	}
	if (p.how.x == 1 || p.how.x == 3 ||
		p.how.x == 4) { // 1: a small blur, four looks 1.25 dots away; 3: the middle of three of them, looked at in the
						// same way; 4: the picture at half size
		vec2 far_ = p.how.x == 4 ? 0.25 / GAME : 1.25 / (GAME * 0.5); // the game's own dots, whatever size ours has
		for (int i = 0; i < 4; i++) {
			vec2 w = uv + far_ * vec2(float(i & 1) * 2.0 - 1.0, float(i >> 1) * 2.0 - 1.0);
			o += p.how.x == 3
						 ? (textureLod(a, w, 0.0).rgb + textureLod(b, w, 0.0).rgb + textureLod(c, w, 0.0).rgb) / 3.0
						 : textureLod(a, w, 0.0).rgb;
		}
		imageStore(to, at, vec4(o * 0.25, 1.0));
		return;
	}
	vec4 g = imageLoad(to, at);
	o = g.rgb;
	if (p.how.x == 2) { // laid over
		vec4 k = textureLod(a, uv, 0.0);"

const CENTRE := "		float s = k.a;"
const NEIGHBOURS := "		vec2 px = 0.75 / GAME;
		// cut-outs (hairs, stones: nothing of the picture is left there) are solid things of the 3D picture in the game,
		// so this small blur of the strength leaves them and their edges alone (on purpose not the game's step)
		float s = 0.0, n = 0.0;
		for (int i = 0; i < 9; i++) {
			float at_ = textureLod(a, uv + px * vec2(i % 3 - 1, i / 3 - 1), 0.0).a;
			if (i != 4 && at_ > 0.002) {
				s += at_;
				n++;
			}
		}
		s = k.a > 0.002 && n > 0.0 ? s / n : k.a;"

const LAY_END := "		o = clamp(clamp(o, 0.0, 1.0) * s + (k.rgb - 127.0 / 255.0) * 2.0, 0.0, 1.0);
	} else { // 5: then bent: the finished picture, at half size, is read a little aside and mixed in by the buffer's
			 // own strength (as in the game's own shader programs)
		vec4 q = textureLod(b, uv, 0.0);
		if (q.a > 0.0) o = mix(o, textureLod(a, uv - (q.rg - 127.0 / 255.0) * q.b, 0.0).rgb, q.a);
	}
	if (p.how.y == 1) o += textureLod(c, uv, 0.0).rgb;
	imageStore(to, at, vec4(clamp(o, 0.0, 1.0), g.a));
}"
const GAME := "vec2(640.0, 360.0)"
var full := OS.get_environment("FX_FULL") != "0"
var area := Vector2i()   # the buffers' size now
var sized: Array[RID] = []   # what goes with it
var rd: RenderingDevice
var draw: RID
var lay: RID
var lay_line: RID
var lines := []
var smooth: RID
var plain: RID
var made: Array[RID] = []
var colour: RID
var bent: RID
var glow: RID
var near: RID   # how near the cut-outs are, for all that is drawn after them
var around: RID
var half: RID
var fbs := {}
var small: Array[RID] = []
var buf: RID
var room := 0
var none: RID
var shapes := {}
# FX_TIME: measure the graphics card's time for the effects (card_ms), see live_fx.gd
var card_ms := 0.0
var timing := OS.get_environment("FX_TIME") != ""
# runs that are drawn once with an empty picture, so that every texture, blend and shape has been used before the first
# effect (live_fx.gd, try_out)
var trial := []
## set once a frame by live_fx.gd: heads, pics, who, book = what fx_eval.gd works the pictures out from, many = how
## many, seen = the camera; runs = [[first, count, texture, shape key or "", blend, to]] (blend and to: see effect.gd);
## meshes = shape key -> floats (5 a corner)
var heads := PackedByteArray()
var pics := PackedByteArray()
var who := PackedByteArray()
var book := PackedFloat32Array()
var many := 0
var seen := PackedFloat32Array()
var runs := []
var meshes := {}
const Eval := preload("res://fx_eval.gd")
var eval: RID
var eval_line: RID
var ins: Array[RID] = [RID(), RID(), RID(), RID()]
var rooms := [0, 0, 0, 0]
var booked := 0

func _init(centre_alpha := false, soft_edge := false) -> void:
	if centre_alpha or soft_edge:
		full = true
	effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
	access_resolved_color = true
	access_resolved_depth = true
	RenderingServer.call_on_render_thread(_make.bind(centre_alpha, soft_edge))

func _keep(r: RID) -> RID:
	made.append(r)
	return r

func _pic(size: Vector2i, f: int, use: int) -> RID:
	var t := RDTextureFormat.new()
	t.width = size.x
	t.height = size.y
	t.format = f
	t.usage_bits = use | RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	return rd.texture_create(t, RDTextureView.new())

# Leave the default source byte for byte as it was.
static func _shader(head: String, original: String, changed: String, tail: String, flag: String) -> String:
	if flag.is_empty():
		return VERSION + "\n".join([head, original, tail])
	return VERSION + "\n".join(["#define " + flag, head, "#ifdef " + flag, changed, "#else", original, "#endif", tail])

func _make(centre_alpha: bool, soft_edge: bool) -> void:
	rd = RenderingServer.get_rendering_device()
	if rd == null:
		return
	var s := RDShaderSource.new()
	s.source_vertex = VERT
	s.source_fragment = _shader(FRAG_HEAD, HARD, SOFT, FRAG_END, "SOFT_EDGE" if soft_edge else "")
	var code := rd.shader_compile_spirv_from_source(s)
	if code.compile_error_vertex + code.compile_error_fragment != "":
		push_error(code.compile_error_vertex + code.compile_error_fragment)
		return
	draw = _keep(rd.shader_create_from_spirv(code))
	s = RDShaderSource.new()
	s.source_compute = _shader(LAY_HEAD, NEIGHBOURS, CENTRE, LAY_END,
			"CENTRE_ALPHA" if centre_alpha else "").replace("GAME", GAME)
	code = rd.shader_compile_spirv_from_source(s)
	if code.compile_error_compute != "":
		push_error(code.compile_error_compute)
		return
	lay = _keep(rd.shader_create_from_spirv(code))
	lay_line = rd.compute_pipeline_create(lay)
	s = RDShaderSource.new()
	s.source_compute = Eval.EVAL
	code = rd.shader_compile_spirv_from_source(s)
	if code.compile_error_compute != "":
		push_error(code.compile_error_compute)
		return
	eval = _keep(rd.shader_create_from_spirv(code))
	eval_line = rd.compute_pipeline_create(eval)
	var n := RDSamplerState.new()
	plain = _keep(rd.sampler_create(n))
	n = RDSamplerState.new()
	n.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	n.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	smooth = _keep(rd.sampler_create(n))
	n = RDSamplerState.new()
	n.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	n.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	n.repeat_u = RenderingDevice.SAMPLER_REPEAT_MODE_REPEAT
	n.repeat_v = RenderingDevice.SAMPLER_REPEAT_MODE_REPEAT
	# the pictures of 3D shapes go on beyond their edge
	around = _keep(rd.sampler_create(n))
	_resize(Vector2i(640, 360))
	none = _keep(rd.storage_buffer_create(32))
	# cut-outs hide what lies behind and inside them, as in the game: they alone write their depth (the seventh)
	# mixed, added, subtracted; the strength (alpha) only shrinks under mixed ones; 3 to 5 the same for the bending
	# buffer, whose strength begins at 0 and gathers
	for n_ in 7:
		var i: int = n_ % 3
		var b := RDPipelineColorBlendStateAttachment.new()
		b.enable_blend = true
		b.src_color_blend_factor = RenderingDevice.BLEND_FACTOR_SRC_ALPHA
		b.dst_color_blend_factor = RenderingDevice.BLEND_FACTOR_ONE_MINUS_SRC_ALPHA if i == 0 \
				else RenderingDevice.BLEND_FACTOR_ONE
		b.color_blend_op = RenderingDevice.BLEND_OP_REVERSE_SUBTRACT if i == 2 else RenderingDevice.BLEND_OP_ADD
		b.src_alpha_blend_factor = RenderingDevice.BLEND_FACTOR_ZERO if n_ < 3 or n_ == 6 \
				else RenderingDevice.BLEND_FACTOR_SRC_ALPHA
		b.dst_alpha_blend_factor = RenderingDevice.BLEND_FACTOR_ONE_MINUS_SRC_ALPHA if i == 0 \
				else RenderingDevice.BLEND_FACTOR_ONE
		var st := RDPipelineColorBlendState.new()
		st.attachments = [b]
		var deep := RDPipelineDepthStencilState.new()
		deep.enable_depth_test = n_ < 3 or n_ == 6
		deep.enable_depth_write = n_ == 6
		deep.depth_compare_operator = RenderingDevice.COMPARE_OP_GREATER_OR_EQUAL
		var form := rd.framebuffer_get_format(fbs[2 if n_ in [3, 4, 5] else 0])
		lines.append(rd.render_pipeline_create(draw, form, RenderingDevice.INVALID_FORMAT_ID,
				RenderingDevice.RENDER_PRIMITIVE_TRIANGLES, RDPipelineRasterizationState.new(),
				RDPipelineMultisampleState.new(), deep, st))

## the buffers for a picture of another size
func _resize(to: Vector2i) -> void:
	if to == area:
		return
	area = to
	for t in sized:
		rd.free_rid(t)
	var target := RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT
	colour = _pic(area, RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM, target)
	glow = _pic(area, RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM, target)
	bent = _pic(area, RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM, target)
	near = _pic(area, RenderingDevice.DATA_FORMAT_D32_SFLOAT,
			RenderingDevice.TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
	# goes with its picture
	for i in 3:
		fbs[i] = rd.framebuffer_create([[colour, near], [glow, near], [bent]][i])
	half = _pic(area, RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT, RenderingDevice.TEXTURE_USAGE_STORAGE_BIT)
	small.clear()
	for k in 5:
		small.append(_pic(area / 2, RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT,
				RenderingDevice.TEXTURE_USAGE_STORAGE_BIT))
	sized.assign([colour, glow, bent, near, half] + small)

func _notification(what: int) -> void:
	if what == NOTIFICATION_PREDELETE and rd != null:
		for r in made + sized + [buf] + ins + shapes.values().map(func(x): return x[0]):
			if r.is_valid():
				rd.free_rid(r)

func _tex(binding: int, t: RID, s: RID) -> RDUniform:
	var u := RDUniform.new()
	u.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	u.binding = binding
	u.add_id(s)
	u.add_id(t)
	return u

func _buf(b: RID, binding := 0) -> RDUniform:
	var u := RDUniform.new()
	u.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
	u.binding = binding
	u.add_id(b)
	return u

func _render_callback(_type: int, data: RenderData) -> void:
	var list := runs
	var testing := list.is_empty() and not trial.is_empty()
	if testing:
		list = trial
	if rd == null or list.is_empty() or lines.size() < 7:
		return
	var buffers := data.get_render_scene_buffers() as RenderSceneBuffersRD
	var scene := data.get_render_scene_data()
	if buffers == null or scene == null:
		return
	if timing:   # the time stamps of an earlier picture
		var at := {}
		for i in rd.get_captured_timestamps_count():
			at[rd.get_captured_timestamp_name(i)] = rd.get_captured_timestamp_gpu_time(i)
		if at.has("fx a") and at.has("fx b"):
			card_ms = (at["fx b"] - at["fx a"]) / 1e6
		rd.capture_timestamp("fx a")
	var size := buffers.get_internal_size()
	if size.x == 0 or size.y == 0:
		return
	_resize((size if full else size / 2).max(Vector2i(2, 2)))
	var side := clampi(ceili(1440.0 / area.y), 1, 4)
	_work_out()
	if testing:
		rd.buffer_clear(buf, 0, PIC)
	var m := scene.get_cam_projection() * Projection(scene.get_cam_transform().affine_inverse())
	var push := PackedFloat32Array([m.x.x, m.x.y, m.x.z, m.x.w, m.y.x, m.y.y, m.y.z, m.y.w, m.z.x, m.z.y, m.z.z,
			m.z.w, m.w.x, m.w.y, m.w.z, m.w.w]).to_byte_array()
	push.resize(80)
	var set1 := UniformSetCacheRD.get_cache(draw, 1, [_buf(buf), _tex(1, buffers.get_depth_layer(0), plain)])
	var used := [true, false, false]
	for r in list:
		used[1] = used[1] or r[5] & 0x20 != 0
		used[2] = used[2] or r[5] & 0x0D == 0 and r[5] & 2 != 0
	for t in 3:
		if not used[t]:
			continue
		var l := rd.draw_list_begin(fbs[t], RenderingDevice.DRAW_CLEAR_COLOR_0
				| (RenderingDevice.DRAW_CLEAR_DEPTH if t < 2 else 0),
				PackedColorArray([[Color(127 / 255.0, 127 / 255.0, 127 / 255.0, 1), Color(0, 0, 0, 1),
				Color(127 / 255.0, 127 / 255.0, 127 / 255.0, 0)][t]]), 0.0)
		var line := -1
		for r in list:
			var to: int = r[5]
			if not (to & 0x0D if t == 0 else to & 0x20 if t == 1 else to & 0x0D == 0 and to & 2):
				continue
			var tex := RenderingServer.texture_get_rd_texture(r[2])
			if not tex.is_valid():
				continue
			var b: int = [0, 1, 0, 2][r[4]]
			var shape := none
			var n := 6
			if r[3] != "":
				if not shapes.has(r[3]):
					var f: PackedFloat32Array = meshes[r[3]]
					shapes[r[3]] = [rd.storage_buffer_create(f.size() * 4, f.to_byte_array()), f.size() / 5]
				shape = shapes[r[3]][0]
				n = shapes[r[3]][1]
			var way := b + 3 if t == 2 else 6 if r[4] == 2 else b
			if line != way:
				rd.draw_list_bind_render_pipeline(l, lines[way])
				line = way
				rd.draw_list_bind_uniform_set(l, set1, 1)
			rd.draw_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(draw, 0,
					[_tex(0, tex, around if r[3] != "" else smooth)]), 0)
			rd.draw_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(draw, 2, [_buf(shape)]), 2)
			push.encode_s32(64, r[0])
			push.encode_s32(68, int(r[3] != ""))
			push.encode_s32(72, t | area.x << 4)
			push.encode_s32(76, (3 if r[4] == 2 else b) | side << 4)
			rd.draw_list_set_push_constant(l, push, 80)
			rd.draw_list_draw(l, false, r[1], n)
		rd.draw_list_end()
	var color := buffers.get_color_layer(0)
	if used[1]:
		_step([0, 0, 0, 0], [glow], small[0], area / 2)
		for k in 3:
			_step([1, 0, 0, 0], [small[k]], small[k + 1], area / 2)
		_step([3, 0, 0, 0], [small[1], small[2], small[3]], small[4], area / 2)
	_step([2, int(used[1] and not used[2]), 0, 0], [colour, colour, small[4]], color, size)
	if used[2]:
		_step([4, 0, 0, 0], [color], half, area)
		_step([5, int(used[1]), 0, 0], [half, bent, small[4]], color, size)
	if timing:
		rd.capture_timestamp("fx b")
	if testing:
		trial = []

## lets the graphics card work out the pictures into buf
func _work_out() -> void:
	if room < maxi(many, 1) * PIC:
		if buf.is_valid():
			rd.free_rid(buf)
		room = maxi(many * PIC * 2, 262144)
		buf = rd.storage_buffer_create(room)
	for i in 4:
		var from: PackedByteArray = [PackedByteArray(), heads, pics, who][i]
		var need := book.size() * 4 if i == 0 else from.size()
		if rooms[i] < maxi(need, 16):
			if ins[i].is_valid():
				rd.free_rid(ins[i])
			rooms[i] = maxi(need * 2, 262144 if i == 0 else 65536)
			ins[i] = rd.storage_buffer_create(rooms[i])
			if i == 0:
				booked = 0
		if i > 0:
			if need > 0:
				rd.buffer_update(ins[i], 0, need, from)
		elif booked < book.size():
			# only what is new in the book
			var more := book.slice(booked).to_byte_array()
			rd.buffer_update(ins[0], booked * 4, more.size(), more)
			booked = book.size()
	if many == 0:
		return
	var push := seen.to_byte_array()
	push.append_array(PackedInt32Array([many, 0, 0, 0]).to_byte_array())
	var l := rd.compute_list_begin()
	rd.compute_list_bind_compute_pipeline(l, eval_line)
	rd.compute_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(eval, 0,
			[_buf(ins[0], 0), _buf(ins[1], 1), _buf(ins[2], 2), _buf(ins[3], 3), _buf(buf, 4)]), 0)
	rd.compute_list_set_push_constant(l, push, 64)
	rd.compute_list_dispatch(l, (many + 63) / 64, 1, 1)
	rd.compute_list_end()

## for the lists: the pictures as they were last drawn
func drawn() -> PackedByteArray:
	return PackedByteArray() if rd == null or not buf.is_valid() or many == 0 else rd.buffer_get_data(buf, 0,
			many * PIC)

## one step of LAY: how = its number and whether there is a glow, from = up to three pictures, to = the target
func _step(how: Array, from: Array, to: RID, area: Vector2i) -> void:
	var u := []
	for i in 3:
		u.append(_tex(i, from[i] if i < from.size() else from[0], smooth))
	var o := RDUniform.new()
	o.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	o.binding = 3
	o.add_id(to)
	u.append(o)
	var l := rd.compute_list_begin()
	rd.compute_list_bind_compute_pipeline(l, lay_line)
	rd.compute_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(lay, 0, u), 0)
	rd.compute_list_set_push_constant(l, PackedInt32Array(how).to_byte_array(), 16)
	rd.compute_list_dispatch(l, (area.x + 7) / 8, (area.y + 7) / 8, 1)
	rd.compute_list_end()
