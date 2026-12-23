extends CompositorEffect
## The game's own way to draw its effects, on the graphics card in one go:
## 1. all pictures, record by record and part by part, into a buffer of half size with 8 bits a colour, middle grey = nothing. Every added picture is cut at
##    white and every subtracted one at black before the next comes, which is where the colours of Goku's change come from (white less orange = blue-green);
##    the strength in the buffer says how much of the 3D picture is left. 2. the glowing ones also into a glow buffer. 3. the bending ones into a bending buffer.
## 4. laid over: picture x strength + (buffer - 0.5) x 2 + glow, read a little aside where something bends.
## One list for all pictures (96 bytes each), one draw per change of texture: no scene nodes. The camera's picture must hold screen colours.
const PIC := 96
const VERT := "#version 450
struct Pic { vec4 x; vec4 y; vec4 z; vec4 o; vec4 tint; vec4 cell; };
layout(set = 1, binding = 0, std430) restrict readonly buffer Pics { Pic pic[]; };
layout(set = 2, binding = 0, std430) restrict readonly buffer Shape { float shape[]; };
layout(push_constant, std430) uniform P { mat4 view; ivec4 how; } p;   // how: first picture, 1 = a 3D shape, target 0 colour 1 glow 2 bending, blend
layout(location = 0) out vec2 uv; layout(location = 1) flat out vec4 tint; layout(location = 2) flat out vec4 cell; layout(location = 3) flat out int flags;
void main() {
	Pic q = pic[p.how.x + gl_InstanceIndex]; vec3 v;
	if (p.how.y == 1) { int i = gl_VertexIndex * 5; v = vec3(shape[i], shape[i + 1], shape[i + 2]); uv = vec2(shape[i + 3], shape[i + 4]); }
	else { uv = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1))[gl_VertexIndex]; v = vec3(uv.x - 0.5, 0.5 - uv.y, 0.0); }
	tint = q.tint; cell = q.cell; flags = int(q.x.w);
	gl_Position = p.view * vec4(q.x.xyz * v.x + q.y.xyz * v.y + q.z.xyz * v.z + q.o.xyz, 1.0);
	gl_Position.z = clamp(gl_Position.z, 0.0, gl_Position.w);
}"
const FRAG := "#version 450
layout(set = 0, binding = 0) uniform sampler2D tex; layout(set = 1, binding = 1) uniform sampler2D depth;
layout(push_constant, std430) uniform P { mat4 view; ivec4 how; } p;
layout(location = 0) in vec2 uv; layout(location = 1) flat in vec4 tint; layout(location = 2) flat in vec4 cell; layout(location = 3) flat in int flags;
layout(location = 0) out vec4 o;
void main() {
	vec2 at = uv;
	if ((flags & 1) != 0) { vec2 q = uv * 2.0, f = fract(q); at = q.x < 1.0 ? (q.y < 1.0 ? f : vec2(1.0 - f.y, f.x)) : (q.y < 1.0 ? vec2(f.y, 1.0 - f.x) : 1.0 - f); }
	if ((flags & 2) != 0) at = vec2(1.0 - at.y, at.x);
	vec4 t = texture(tex, cell.xy + at * cell.zw);
	if ((flags & 4) == 0 && gl_FragCoord.z < texelFetch(depth, ivec2(gl_FragCoord.xy / HALF * vec2(textureSize(depth, 0))), 0).r) discard;
	vec3 c = clamp(t.rgb * tint.rgb, 0.0, 1.0); float a = clamp(t.a * tint.a, 0.0, 1.0);
	if (a <= 0.0) discard;
	if (p.how.z == 2) o = vec4(c, a);
	else if (p.how.z == 1) o = vec4(c, a);
	else if (p.how.w == 0) o = vec4(c * 0.5 + 0.5, a);
	else o = vec4(c * ((flags & 8) != 0 ? 1.0 : 0.5), a);
}"
const LAY := "#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D a; layout(set = 0, binding = 1) uniform sampler2D b; layout(set = 0, binding = 2) uniform sampler2D c; layout(set = 0, binding = 3) uniform sampler2D d;
layout(set = 0, binding = 4) uniform sampler2D e; layout(set = 0, binding = 5) uniform sampler2D f; layout(set = 0, binding = 6, rgba16f) uniform restrict image2D to;
layout(push_constant, std430) uniform P { ivec4 how; } p;
void main() {
	ivec2 at = ivec2(gl_GlobalInvocationID.xy), size = imageSize(to); if (at.x >= size.x || at.y >= size.y) return;
	vec2 uv = (vec2(at) + 0.5) / vec2(size);
	if (p.how.x == 0) {   // what is bright enough to glow
		vec3 k = textureLod(a, uv, 0.0).rgb; imageStore(to, at, vec4(dot(k, vec3(0.2125, 0.7154, 0.0721)) > 0.45 ? k : vec3(0.0), 1.0)); return;
	}
	if (p.how.x == 3) { imageStore(to, at, texelFetch(a, at, 0)); return; }
	if (p.how.x == 1) {   // one direction of a soft blur
		vec2 s = vec2(p.how.yz) / vec2(textureSize(a, 0)); vec3 k = vec3(0.0); float all = 0.0;
		for (int i = -6; i <= 6; i++) { float w = exp(-float(i * i) / 12.5); all += w; k += textureLod(a, uv + s * float(i), 0.0).rgb * w; }
		imageStore(to, at, vec4(k / all, 1.0)); return;
	}
	vec4 g = imageLoad(to, at);   // only the 3D picture is bent, the effects are laid over it afterwards (Sasuke's black cloud keeps its soft edge)
	if (p.how.y == 1) { vec3 q = textureLod(c, uv, 0.0).rgb; g = vec4(textureLod(a, uv - (q.rg - 0.5) * q.b, 0.0).rgb, g.a); }
	vec4 k = textureLod(b, uv, 0.0); vec2 px = 1.0 / vec2(textureSize(b, 0)); float s = k.a;
	for (int i = 0; i < 9; i++) if (i != 4) s += textureLod(b, uv + px * vec2(i % 3 - 1, i / 3 - 1), 0.0).a;
	vec3 o = clamp(g.rgb, 0.0, 1.0) * s / 9.0 + (k.rgb - 0.5) * 2.0;
	if (p.how.z == 1) o += (textureLod(d, uv, 0.0).rgb + textureLod(e, uv, 0.0).rgb + textureLod(f, uv, 0.0).rgb) / 3.0;
	imageStore(to, at, vec4(clamp(o, 0.0, 1.0), g.a));
}"
const HALF := Vector2i(640, 360)
var rd: RenderingDevice; var draw: RID; var lay: RID; var lay_line: RID; var lines := []; var smooth: RID; var plain: RID; var made: Array[RID] = []
var colour: RID; var bent: RID; var glow: RID; var copy: RID; var copy_size := Vector2i.ZERO; var fbs := {}; var small: Array[RID] = []; var buf: RID; var room := 0; var none: RID; var shapes := {}
## set once a picture by live_fx.gd: heads, pics, who, book = what fx_eval.gd works the pictures out from, many = how many, seen = the camera; runs = [[first, count, texture, shape key or "", blend, to]]; meshes = shape key -> floats (5 a corner)
var card_ms := 0.0; var timing := OS.get_environment("FX_TIME") != ""
var heads := PackedByteArray(); var pics := PackedByteArray(); var who := PackedByteArray(); var book := PackedFloat32Array(); var many := 0; var seen := PackedFloat32Array(); var runs := []; var meshes := {}
const Eval := preload("res://fx_eval.gd"); var eval: RID; var eval_line: RID; var ins: Array[RID] = [RID(), RID(), RID(), RID()]; var rooms := [0, 0, 0, 0]; var booked := 0

func _init() -> void:
	effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT; access_resolved_color = true; access_resolved_depth = true
	RenderingServer.call_on_render_thread(_make)

func _keep(r: RID) -> RID: made.append(r); return r
func _pic(size: Vector2i, f: int, use: int) -> RID:
	var t := RDTextureFormat.new(); t.width = size.x; t.height = size.y; t.format = f; t.usage_bits = use | RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	return rd.texture_create(t, RDTextureView.new())
func _make() -> void:
	rd = RenderingServer.get_rendering_device()
	if rd == null: return
	var s := RDShaderSource.new(); s.source_vertex = VERT; s.source_fragment = FRAG.replace("HALF", "vec2(%d.0, %d.0)" % [HALF.x, HALF.y]); var code := rd.shader_compile_spirv_from_source(s)
	if code.compile_error_vertex + code.compile_error_fragment != "": push_error(code.compile_error_vertex + code.compile_error_fragment); rd = null; return
	draw = _keep(rd.shader_create_from_spirv(code))
	s = RDShaderSource.new(); s.source_compute = LAY; code = rd.shader_compile_spirv_from_source(s)
	if code.compile_error_compute != "": push_error(code.compile_error_compute); rd = null; return
	lay = _keep(rd.shader_create_from_spirv(code)); lay_line = rd.compute_pipeline_create(lay)
	s = RDShaderSource.new(); s.source_compute = Eval.EVAL; code = rd.shader_compile_spirv_from_source(s)
	if code.compile_error_compute != "": push_error(code.compile_error_compute); rd = null; return
	eval = _keep(rd.shader_create_from_spirv(code)); eval_line = rd.compute_pipeline_create(eval)
	var n := RDSamplerState.new(); plain = _keep(rd.sampler_create(n)); n = RDSamplerState.new(); n.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR; n.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR; smooth = _keep(rd.sampler_create(n))
	var target := RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT
	colour = _keep(_pic(HALF, RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM, target)); glow = _keep(_pic(HALF, RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM, target)); bent = _keep(_pic(HALF, RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM, target))
	for i in 3: fbs[i] = rd.framebuffer_create([[colour, glow, bent][i]])      # goes with its picture
	for d in [2, 4, 8]: for k in 2: small.append(_keep(_pic(HALF / d, RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT, RenderingDevice.TEXTURE_USAGE_STORAGE_BIT)))
	none = _keep(rd.storage_buffer_create(32))
	var form := rd.framebuffer_get_format(fbs[0])
	for i in 3:      # mixed, added, subtracted; the strength (alpha) only shrinks under mixed ones
		var b := RDPipelineColorBlendStateAttachment.new(); b.enable_blend = true
		b.src_color_blend_factor = RenderingDevice.BLEND_FACTOR_SRC_ALPHA; b.dst_color_blend_factor = RenderingDevice.BLEND_FACTOR_ONE_MINUS_SRC_ALPHA if i == 0 else RenderingDevice.BLEND_FACTOR_ONE
		b.color_blend_op = RenderingDevice.BLEND_OP_REVERSE_SUBTRACT if i == 2 else RenderingDevice.BLEND_OP_ADD
		b.src_alpha_blend_factor = RenderingDevice.BLEND_FACTOR_ZERO; b.dst_alpha_blend_factor = RenderingDevice.BLEND_FACTOR_ONE_MINUS_SRC_ALPHA if i == 0 else RenderingDevice.BLEND_FACTOR_ONE
		var st := RDPipelineColorBlendState.new(); st.attachments = [b]
		lines.append(rd.render_pipeline_create(draw, form, RenderingDevice.INVALID_FORMAT_ID, RenderingDevice.RENDER_PRIMITIVE_TRIANGLES, RDPipelineRasterizationState.new(), RDPipelineMultisampleState.new(), RDPipelineDepthStencilState.new(), st))

func _notification(what: int) -> void:
	if what == NOTIFICATION_PREDELETE and rd != null:
		for r in made + [copy, buf] + ins + shapes.values().map(func(x): return x[0]): if r.is_valid(): rd.free_rid(r)

func _tex(binding: int, t: RID, s: RID) -> RDUniform:
	var u := RDUniform.new(); u.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE; u.binding = binding; u.add_id(s); u.add_id(t); return u
func _buf(b: RID, binding := 0) -> RDUniform:
	var u := RDUniform.new(); u.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER; u.binding = binding; u.add_id(b); return u

func _render_callback(_type: int, data: RenderData) -> void:
	var list := runs
	if rd == null or list.is_empty() or lines.size() < 3: return
	var buffers := data.get_render_scene_buffers() as RenderSceneBuffersRD; var scene := data.get_render_scene_data()
	if buffers == null or scene == null: return
	if timing:      # the time stamps of an earlier picture
		var at := {}
		for i in rd.get_captured_timestamps_count(): at[rd.get_captured_timestamp_name(i)] = rd.get_captured_timestamp_gpu_time(i)
		if at.has("fx a") and at.has("fx b"): card_ms = (at["fx b"] - at["fx a"]) / 1e6
		rd.capture_timestamp("fx a")
	var size := buffers.get_internal_size()
	if size.x == 0 or size.y == 0: return
	_work_out()
	var m := scene.get_cam_projection() * Projection(scene.get_cam_transform().affine_inverse()); var push := PackedFloat32Array([m.x.x, m.x.y, m.x.z, m.x.w, m.y.x, m.y.y, m.y.z, m.y.w, m.z.x, m.z.y, m.z.z, m.z.w, m.w.x, m.w.y, m.w.z, m.w.w]).to_byte_array(); push.resize(80)
	var set1 := UniformSetCacheRD.get_cache(draw, 1, [_buf(buf), _tex(1, buffers.get_depth_layer(0), plain)])
	var used := [true, false, false]
	for r in list: used[1] = used[1] or r[5] & 0x20 != 0; used[2] = used[2] or r[5] & 0x3D == 0 and r[5] & 2 != 0
	for t in 3:
		if not used[t]: continue
		var l := rd.draw_list_begin(fbs[t], RenderingDevice.DRAW_CLEAR_COLOR_0, PackedColorArray([[Color(0.5, 0.5, 0.5, 1), Color(0, 0, 0, 1), Color(0.5, 0.5, 0, 1)][t]]))
		var line := -1
		for r in list:
			var to: int = r[5]
			if not (to & 0x0D if t == 0 else to & 0x20 if t == 1 else to & 0x3D == 0 and to & 2): continue
			var tex := RenderingServer.texture_get_rd_texture(r[2])
			if not tex.is_valid(): continue
			var b: int = [0, 1, 0, 2][r[4]]; var shape := none; var n := 6
			if r[3] != "":
				if not shapes.has(r[3]): var f: PackedFloat32Array = meshes[r[3]]; shapes[r[3]] = [rd.storage_buffer_create(f.size() * 4, f.to_byte_array()), f.size() / 5]
				shape = shapes[r[3]][0]; n = shapes[r[3]][1]
			if line != b: rd.draw_list_bind_render_pipeline(l, lines[b]); line = b; rd.draw_list_bind_uniform_set(l, set1, 1)
			rd.draw_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(draw, 0, [_tex(0, tex, smooth)]), 0); rd.draw_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(draw, 2, [_buf(shape)]), 2)
			push.encode_s32(64, r[0]); push.encode_s32(68, int(r[3] != "")); push.encode_s32(72, t); push.encode_s32(76, b)
			rd.draw_list_set_push_constant(l, push, 80); rd.draw_list_draw(l, false, r[1], n)
		rd.draw_list_end()
	var color := buffers.get_color_layer(0)
	if used[2]:
		if copy_size != size:
			if copy.is_valid(): rd.free_rid(copy)
			copy = _pic(size, RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT, RenderingDevice.TEXTURE_USAGE_STORAGE_BIT); copy_size = size
		_step([3, 0, 0, 0], [color], copy, size)
	if used[1]:
		_step([0, 0, 0, 0], [glow], small[0], HALF / 2)
		for k in 3:
			var area: Vector2i = HALF / int([2, 4, 8][k])
			if k > 0: _step([1, 0, 0, 0], [small[0]], small[2 * k], area)
		for k in 3:
			var area: Vector2i = HALF / int([2, 4, 8][k])
			_step([1, 1, 0, 0], [small[2 * k]], small[2 * k + 1], area); _step([1, 0, 1, 0], [small[2 * k + 1]], small[2 * k], area)
	_step([2, int(used[2]), int(used[1]), 0], [copy if used[2] else colour, colour, bent, small[0], small[2], small[4]], color, size)
	if timing: rd.capture_timestamp("fx b")

## lets the card work out the pictures into buf
func _work_out() -> void:
	if room < many * PIC:
		if buf.is_valid(): rd.free_rid(buf)
		room = maxi(many * PIC * 2, 65536); buf = rd.storage_buffer_create(room)
	for i in 4:
		var from: PackedByteArray = [PackedByteArray(), heads, pics, who][i]; var need := book.size() * 4 if i == 0 else from.size()
		if rooms[i] < need:
			if ins[i].is_valid(): rd.free_rid(ins[i])
			rooms[i] = maxi(need * 2, 262144 if i == 0 else 16384); ins[i] = rd.storage_buffer_create(rooms[i])
			if i == 0: booked = 0
		if i > 0: rd.buffer_update(ins[i], 0, need, from)
		elif booked < book.size(): var more := book.slice(booked).to_byte_array(); rd.buffer_update(ins[0], booked * 4, more.size(), more); booked = book.size()      # only what is new in the book
	var push := seen.to_byte_array(); push.append_array(PackedInt32Array([many, 0, 0, 0]).to_byte_array())
	var l := rd.compute_list_begin(); rd.compute_list_bind_compute_pipeline(l, eval_line); rd.compute_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(eval, 0, [_buf(ins[0], 0), _buf(ins[1], 1), _buf(ins[2], 2), _buf(ins[3], 3), _buf(buf, 4)]), 0)
	rd.compute_list_set_push_constant(l, push, 64); rd.compute_list_dispatch(l, (many + 63) / 64, 1, 1); rd.compute_list_end()
## for the lists: the pictures as they were last drawn
func drawn() -> PackedByteArray: return PackedByteArray() if rd == null or not buf.is_valid() or many == 0 else rd.buffer_get_data(buf, 0, many * PIC)

func _step(how: Array, from: Array, to: RID, area: Vector2i) -> void:
	var u := []; for i in 6: u.append(_tex(i, from[i] if i < from.size() else from[0], smooth))
	var o := RDUniform.new(); o.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE; o.binding = 6; o.add_id(to); u.append(o)
	var l := rd.compute_list_begin(); rd.compute_list_bind_compute_pipeline(l, lay_line); rd.compute_list_bind_uniform_set(l, UniformSetCacheRD.get_cache(lay, 0, u), 0)
	rd.compute_list_set_push_constant(l, PackedInt32Array(how).to_byte_array(), 16); rd.compute_list_dispatch(l, (area.x + 7) / 8, (area.y + 7) / 8, 1); rd.compute_list_end()
