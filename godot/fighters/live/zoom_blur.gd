extends CanvasLayer
## What the game lays over the finished 3D picture, under the bars and text: the zoom blur and its fades.
## The game's zoom blur (Goku's change, Sasuke's fireball): the finished picture smeared away from its middle, mixed in
## from the middle outwards.
## The game does it in three passes of ten looks on a 320 x 180 copy, each look 0.01543 nearer to the middle; here in
## one pass with the same total.
const CODE := "shader_type canvas_item;
uniform sampler2D screen : hint_screen_texture, filter_linear_mipmap, repeat_disable;
uniform float strength = 0.0;
uniform float from = 0.01104;
uniform float over = 0.41501;
uniform float weight[28];
uniform float aspect = 1.7778;
uniform vec4 box = vec4(0.0, 0.0, 1.0, 1.0); // the part of the window it works in: place, size
void fragment() {
	vec2 d = (SCREEN_UV - box.xy) / box.zw - 0.5;
	float r = length(d * vec2(aspect, 1.0));
	vec3 c = vec3(0.0);
	for (int i = 0; i < 28; i++) c += textureLod(screen, box.xy + box.zw * (0.5 + d * pow(1.0 - 0.01543, float(i))), 2.0).rgb * weight[i];
	COLOR = vec4(c, min(strength, strength * max(r - from, 0.0) / over));
}"
var mat := material()
var pane := ColorRect.new()
var fade := ColorRect.new()   # white flashes and cuts to black in an Ultimate Attack

func _init() -> void:
	pane.material = mat
	pane.set_anchors_preset(Control.PRESET_FULL_RECT)
	pane.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(pane)
	fade.set_anchors_preset(Control.PRESET_FULL_RECT)
	fade.mouse_filter = Control.MOUSE_FILTER_IGNORE
	fade.visible = false
	add_child(fade)
	visible = false
	layer = 2

static func material() -> ShaderMaterial:
	var m := ShaderMaterial.new()
	m.shader = Shader.new()
	m.shader.code = CODE
	var one := [0.11431, 0.11374, 0.11205, 0.10928, 0.10552, 0.10088, 0.09548, 0.08947, 0.08301, 0.07624]
	var w := [1.0]
	for k in 3:
		var n := []
		n.resize(w.size() + 9)
		n.fill(0.0)
		for i in w.size():
			for j in 10:
				n[i + j] += w[i] * one[j]
		w = n
	m.set_shader_parameter("weight", PackedFloat32Array(w))
	return m

func fit() -> void:
	var size := get_viewport().get_visible_rect().size
	mat.set_shader_parameter("aspect", size.x / maxf(size.y, 1.0))

func set_blur(strength: float, from: float, over: float) -> void:
	pane.visible = strength > 0.0
	visible = pane.visible or fade.visible
	if not pane.visible:
		return
	set_values(mat, strength, from, over, get_viewport().get_visible_rect().size)

static func set_values(m: ShaderMaterial, strength: float, from: float, over: float, size: Vector2) -> void:
	m.set_shader_parameter("strength", strength)
	m.set_shader_parameter("from", from)
	m.set_shader_parameter("over", maxf(over, 0.001))
	m.set_shader_parameter("aspect", size.x / maxf(size.y, 1.0))

## the colour, its alpha = how much of it
func set_fade(c: Color) -> void:
	fade.visible = c.a > 0.0
	fade.color = c
	visible = pane.visible or fade.visible
