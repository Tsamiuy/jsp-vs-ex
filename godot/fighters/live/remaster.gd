extends RefCounted

const PARTS := ["DOWNSAMPLE", "GRADE", "LIGHT", "BLOOM", "CEL_SMOOTH", "FX_FULL", "FX_SOFT",
		"SHADOW_SCALE", "SHADOW_PCF"]

var parts := PackedStringArray()
var post := false
var explicit_parts := false

func _init(env: Dictionary) -> void:
	var names: String = env.get("REMASTER_PARTS", OS.get_environment("REMASTER_PARTS"))
	explicit_parts = not names.strip_edges().is_empty()
	if not explicit_parts:
		parts = PackedStringArray(PARTS)
	else:
		for word in names.to_upper().split(",", false):
			var key := word.strip_edges()
			if key in PARTS:
				parts.append(key)
			else:
				push_warning("Unknown REMASTER_PARTS entry " + key)
	post = "LIGHT" in parts or "GRADE" in parts or "BLOOM" in parts

func shadows(sun: DirectionalLight3D, level: int) -> void:
	if not sun.shadow_enabled:
		return
	if level < 2 and ("SHADOW_SCALE" in parts or "SHADOW_PCF" in parts):
		RenderingServer.directional_shadow_atlas_set_size(4096, false)
	if "SHADOW_PCF" in parts:
		RenderingServer.directional_soft_shadow_filter_set_quality(RenderingServer.SHADOW_QUALITY_SOFT_HIGH)
		sun.shadow_blur = 2.0

const LINEAR := """shader_type canvas_item;
render_mode blend_disabled;
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
vec3 lin(vec3 c) {
	return mix(pow((c + 0.055) / 1.055, vec3(2.4)), c / 12.92, lessThanEqual(c, vec3(0.04045)));
}
"""
const BRIGHT := LINEAR + """
uniform sampler2D scene_image : filter_nearest, repeat_disable;
const float threshold = 0.75;
void fragment() {
	ivec2 src = textureSize(scene_image, 0);
	vec2 scale = vec2(src) * SCREEN_PIXEL_SIZE;
	vec2 centre = FRAGCOORD.xy * scale;
	vec2 radius = 0.5 * max(scale, vec2(1.0));
	vec2 lo = max(centre - radius, vec2(0.0));
	vec2 hi = min(centre + radius, vec2(src));
	vec3 acc = vec3(0.0);
	for (int y = int(lo.y); y < int(ceil(hi.y)); y++) {
		float wy = min(float(y + 1), hi.y) - max(float(y), lo.y);
		for (int x = int(lo.x); x < int(ceil(hi.x)); x++) {
			float wx = min(float(x + 1), hi.x) - max(float(x), lo.x);
			acc += wx * wy * lin(texelFetch(scene_image, ivec2(x, y), 0).rgb);
		}
	}
	vec3 o = acc / max((hi.x - lo.x) * (hi.y - lo.y), 1e-6);
	float bw = clamp((dot(o, LUMA) - threshold) / max(1.0 - threshold, 1e-3), 0.0, 1.0);
	COLOR = vec4(o * bw * bw, 1.0);
}
"""
const BLUR := """shader_type canvas_item;
render_mode blend_disabled;
uniform sampler2D small_image : filter_nearest, repeat_disable;
uniform ivec2 axis;
const float weights[5] = float[5](0.2042, 0.1802, 0.1238, 0.0663, 0.0276);
void fragment() {
	ivec2 p = ivec2(FRAGCOORD.xy);
	ivec2 last = textureSize(small_image, 0) - ivec2(1);
	vec3 s = weights[0] * texelFetch(small_image, p, 0).rgb;
	for (int i = 1; i <= 4; i++) {
		ivec2 d = axis * i;
		s += weights[i] * (texelFetch(small_image, clamp(p + d, ivec2(0), last), 0).rgb
				+ texelFetch(small_image, clamp(p - d, ivec2(0), last), 0).rgb);
	}
	COLOR = vec4(s, 1.0);
}
"""
const FINISH := LINEAR + """
uniform sampler2D halo : filter_linear, repeat_disable;
uniform bool bloom;
uniform bool light_curve;
uniform bool grade;
const float strength = 0.3;
const float shadows = 0.25;
const float shoulder = 0.8;
const float stops = 0.0;
const float contrast = 1.06;
const float saturation = 1.12;
const float warmth = 0.03;
vec3 enc(vec3 v) {
	vec3 c = clamp(v, vec3(0.0), vec3(1.0));
	return mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, c * 12.92, lessThanEqual(c, vec3(0.0031308)));
}
void fragment() {
	vec3 o = lin(textureLod(TEXTURE, UV, 0.0).rgb);
	if (bloom) o += strength * textureLod(halo, UV, 0.0).rgb;
	if (grade) o *= exp2(stops);
	if (light_curve) {
		float l0 = max(dot(o, LUMA), 1e-6);
		float t = 1.0 - clamp(l0 / 0.18, 0.0, 1.0);
		float n = l0 * (1.0 + shadows * t * t);
		if (n > shoulder) {
			float e = n - shoulder;
			n = shoulder + e / (1.0 + e / (1.0 - shoulder));
		}
		o *= n / l0;
	}
	if (grade) {
		float l = dot(o, LUMA);
		o = max(mix(vec3(l), o, saturation), vec3(0.0));
		o *= 1.0 + warmth * vec3(1.0, 0.25, -1.0) * (2.0 * clamp(sqrt(l), 0.0, 1.0) - 1.0);
		o = clamp((enc(o) - 0.5) * contrast + 0.5, vec3(0.0), vec3(1.0));
	} else {
		o = enc(o);
	}
	COLOR = vec4(o, 1.0);
}
"""

# Each picture is a child of the viewport that reads it.
class Picture extends TextureRect:
	var scene := SubViewport.new()
	var chain: Array[SubViewport] = []

	func turn(on: bool) -> void:
		visible = on
		if on:
			sync_settings()
		for vp in chain:
			vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS if on else SubViewport.UPDATE_DISABLED

	func attach(camera: Camera3D) -> void:
		sync_settings()
		scene.add_child(camera)
		camera.current = true

	# Read the window directly, even when the single picture is off.
	func sync_settings() -> void:
		var window := get_viewport()
		if scene.msaa_3d != window.msaa_3d:
			scene.msaa_3d = window.msaa_3d
		if scene.screen_space_aa != window.screen_space_aa:
			scene.screen_space_aa = window.screen_space_aa
		if scene.use_taa != window.use_taa:
			scene.use_taa = window.use_taa
		if scene.use_debanding != window.use_debanding:
			scene.use_debanding = window.use_debanding
		if scene.scaling_3d_mode != window.scaling_3d_mode:
			scene.scaling_3d_mode = window.scaling_3d_mode
		if scene.scaling_3d_scale != window.scaling_3d_scale:
			scene.scaling_3d_scale = window.scaling_3d_scale
		if scene.positional_shadow_atlas_size != window.positional_shadow_atlas_size:
			scene.positional_shadow_atlas_size = window.positional_shadow_atlas_size
		if scene.mesh_lod_threshold != window.mesh_lod_threshold:
			scene.mesh_lod_threshold = window.mesh_lod_threshold

	func _process(_delta: float) -> void:
		if visible:
			sync_settings()

	func fit() -> void:
		scene.size = Vector2i(size.round()).max(Vector2i(2, 2))

var shaders := {}

func _material(code: String) -> ShaderMaterial:
	if not shaders.has(code):
		var shader := Shader.new()
		shader.code = code
		shaders[code] = shader
	var mat := ShaderMaterial.new()
	mat.shader = shaders[code]
	return mat

func picture(home: Node, half: bool) -> Picture:
	var out := Picture.new()
	out.z_index = -1
	out.mouse_filter = Control.MOUSE_FILTER_IGNORE
	out.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	out.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	home.add_child(out)
	var finish := _material(FINISH)
	out.material = finish
	finish.set_shader_parameter("light_curve", "LIGHT" in parts)
	finish.set_shader_parameter("grade", "GRADE" in parts)
	finish.set_shader_parameter("bloom", "BLOOM" in parts)
	var parent: Node = out
	var next := finish
	var slot := "halo"
	if "BLOOM" in parts:
		for axis: Vector2i in [Vector2i.DOWN, Vector2i.RIGHT, Vector2i.ZERO]:
			var vp := SubViewport.new()
			vp.size = Vector2i(160, 90) if half else Vector2i(320, 180)
			vp.disable_3d = true
			vp.use_hdr_2d = true
			parent.add_child(vp)
			out.chain.append(vp)
			next.set_shader_parameter(slot, vp.get_texture())
			next = _material(BRIGHT if axis == Vector2i.ZERO else BLUR)
			if axis != Vector2i.ZERO:
				next.set_shader_parameter("axis", axis)
			var pane := ColorRect.new()
			pane.material = next
			pane.size = vp.size
			pane.mouse_filter = Control.MOUSE_FILTER_IGNORE
			vp.add_child(pane)
			parent = vp
			slot = "small_image"
	out.scene.own_world_3d = false
	out.scene.world_3d = home.get_viewport().find_world_3d()
	out.scene.transparent_bg = false
	parent.add_child(out.scene)
	out.chain.append(out.scene)
	out.texture = out.scene.get_texture()
	if "BLOOM" in parts:
		next.set_shader_parameter("scene_image", out.texture)
	if not half:
		out.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		out.resized.connect(out.fit)
		out.fit()
	out.turn(not half)
	return out
