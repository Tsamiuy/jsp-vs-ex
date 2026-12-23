extends CanvasLayer
## The game's zoom blur (Goku's change, Sasuke's fireball): the finished picture smeared away from its middle, mixed in from the middle outwards.
## The game does it in three passes of ten looks on a 320 x 180 copy, each look 0.01543 nearer to the middle; here in one pass with the same total.
const CODE := "shader_type canvas_item;
uniform sampler2D screen : hint_screen_texture, filter_linear_mipmap, repeat_disable;
uniform float strength = 0.0; uniform float from = 0.01104; uniform float over = 0.41501; uniform float weight[28]; uniform float aspect = 1.7778;
void fragment() {
	vec2 d = SCREEN_UV - 0.5; float r = length(d * 2.0 * vec2(aspect, 1.0)); vec3 c = vec3(0.0);
	for (int i = 0; i < 28; i++) c += textureLod(screen, 0.5 + d * pow(1.0 - 0.01543, float(i)), 2.0).rgb * weight[i];
	COLOR = vec4(c, min(strength, strength * max(r - from, 0.0) / over));
}"
var mat := ShaderMaterial.new(); var pane := ColorRect.new()
func _init() -> void:
	mat.shader = Shader.new(); mat.shader.code = CODE; pane.material = mat; pane.set_anchors_preset(Control.PRESET_FULL_RECT); pane.mouse_filter = Control.MOUSE_FILTER_IGNORE; add_child(pane); visible = false; layer = 2
	var one := [0.11431, 0.11374, 0.11205, 0.10928, 0.10552, 0.10088, 0.09548, 0.08947, 0.08301, 0.07624]; var w := [1.0]
	for k in 3:
		var n := []; n.resize(w.size() + 9); n.fill(0.0)
		for i in w.size(): for j in 10: n[i + j] += w[i] * one[j]
		w = n
	mat.set_shader_parameter("weight", PackedFloat32Array(w))
func set_blur(strength: float, from: float, over: float) -> void:
	visible = strength > 0.0
	if not visible: return
	var s := get_viewport().get_visible_rect().size
	mat.set_shader_parameter("strength", strength); mat.set_shader_parameter("from", from); mat.set_shader_parameter("over", maxf(over, 0.001)); mat.set_shader_parameter("aspect", s.x / maxf(s.y, 1.0))
