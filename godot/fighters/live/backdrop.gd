extends MeshInstance3D
## What stands behind the fighters while the game does not draw the stage (Victory Burst, scenes of Ultimate Attacks):
## one colour with streaks over it.
## The game lays both into its light picture before the brightness step, so they are worked out together here, for each
## dot of the screen. Give it the streak picture once (add_child, then streak = texture), then call show_back for every
## picture.
const CODE := "shader_type spatial;
render_mode unshaded, cull_disabled, shadows_disabled, fog_disabled;
uniform sampler2D streak : filter_linear, repeat_disable;
uniform vec4 row_x[32];
uniform vec4 row_y[32];
// a streak is a square: place = its middle, row_x and row_y = its two sides, in the game's axes; row_x.w = how strong;
// tone = its colour
uniform vec4 place[32];
uniform vec4 tone[32];
uniform int count = 0;
uniform vec4 back;
uniform float exposure = 6.0;
void vertex() { POSITION = vec4(VERTEX.xy * 2.0, 0.0, 1.0); } // as far away as can be
void fragment() {
	vec2 at = vec2(SCREEN_UV.x * 2.0 - 1.0, 1.0 - SCREEN_UV.y * 2.0);
	vec3 ray = mat3(INV_VIEW_MATRIX) *
			   vec3(at.x / abs(PROJECTION_MATRIX[0][0]), at.y / abs(PROJECTION_MATRIX[1][1]), -1.0);
	ray.x = -ray.x;
	vec3 eye = INV_VIEW_MATRIX[3].xyz;
	eye.x = -eye.x;
	vec3 paint = back.rgb;
	float alpha = back.a;
	for (int i = 0; i < count; i++) {
		vec3 x = row_x[i].xyz;
		vec3 y = row_y[i].xyz;
		vec3 n = cross(x, y);
		float d = dot(n, ray);
		float t = dot(n, place[i].xyz - eye) / (abs(d) < 1e-12 ? 1e-12 : d);
		if (t < 0.1) {
			continue;
		}
		vec3 h = eye + ray * t - place[i].xyz;
		vec2 p = vec2(dot(h, x) / max(dot(x, x), 1e-12), dot(h, y) / max(dot(y, y), 1e-12));
		if (max(abs(p.x), abs(p.y)) > 0.5) {
			continue;
		}
		float a = textureLod(streak, vec2(p.x + 0.5, 0.5 - p.y), 0.0).a * row_x[i].w;
		paint = mix(paint, tone[i].rgb, a);
		alpha = min(alpha + a, 1.0);
	}
	vec3 c = paint /
			 (4.0 * alpha); // the light picture keeps colour / (4 * alpha), and every streak adds to the alpha
	float l = dot(c, vec3(0.2125, 0.7154, 0.0721)) * exposure;
	if ((CAMERA_VISIBLE_LAYERS & (1u << 19u)) == 0u) {
		ALBEDO = c * 0.25;
	} // the picture stage_view.gd takes its glow from holds light / 4
	else {
		ALBEDO = pow(1.0 - exp(-4.0 * c * (l / (l + 1.0))), vec3(1.0 / 2.2));
	}
}"
var streak: Texture2D: set = _streak
var look := ShaderMaterial.new()

func _init() -> void:
	mesh = QuadMesh.new()
	look.shader = Shader.new()
	look.shader.code = CODE
	material_override = look
	visible = false
	extra_cull_margin = 16384.0
	cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	ignore_occlusion_culling = true

func _streak(t: Texture2D) -> void:
	streak = t
	look.set_shader_parameter("streak", t)

## b = the block of the running game; back = the colour, 0xRRGGBBAA; exposure = the game's brightness step (0 = not
## given: 7.2); at = where the streaks start in the block (their number, then from +16 on 52 bytes each: x, y, place, 4
## numbers each, and the colour; most are black, a few scenes have a black background and coloured streaks)
func show_back(b: PackedByteArray, back: int, exposure: float, at: int) -> void:
	var n := clampi(b.decode_s32(at), 0, 32) if b.size() >= at + 1680 and streak != null else 0
	var x := PackedVector4Array()
	var y := PackedVector4Array()
	var p := PackedVector4Array()
	var c := PackedVector4Array()
	for a: PackedVector4Array in [x, y, p, c]:
		a.resize(32)
	for i in n:
		var o := at + 16 + 52 * i
		x[i] = Vector4(b.decode_float(o), b.decode_float(o + 4), b.decode_float(o + 8),
				(b.decode_u32(o + 48) & 255) / 255.0)
		y[i] = Vector4(b.decode_float(o + 16), b.decode_float(o + 20), b.decode_float(o + 24), 0)
		p[i] = Vector4(b.decode_float(o + 32), b.decode_float(o + 36), b.decode_float(o + 40), 0)
		var tint := b.decode_u32(o + 48)
		c[i] = Vector4(tint >> 24 & 255, tint >> 16 & 255, tint >> 8 & 255, 0) / 255.0
	look.set_shader_parameter("count", n)
	look.set_shader_parameter("row_x", x)
	look.set_shader_parameter("row_y", y)
	look.set_shader_parameter("place", p)
	look.set_shader_parameter("tone", c)
	look.set_shader_parameter("back", Vector4(back >> 24 & 255, back >> 16 & 255, back >> 8 & 255, back & 255) / 255.0)
	look.set_shader_parameter("exposure", exposure if exposure > 0.0 else 7.2)
