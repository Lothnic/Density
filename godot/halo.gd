class_name Halo extends MeshInstance3D
## Light from a film that is developing or lies on the light table, spilling into the dark around it.

const REACH := Vector2(1.9, 1.3)
var look := ShaderMaterial.new()
var shown := 0.0:
	set(k):
		shown = k
		visible = k > 0.001
		set_instance_shader_parameter("show", k * 0.30)

func _init() -> void:
	var m := PlaneMesh.new()
	m.orientation = PlaneMesh.FACE_Z
	m.size = REACH * 2
	m.subdivide_width = 63
	m.subdivide_depth = 43
	mesh = m
	look.shader = preload("res://shaders/halo.gdshader")
	look.set_shader_parameter("reach", REACH)
	material_override = look
	cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	sorting_use_aabb_center = false
	visible = false

## `picture`: where it hangs from the clip, from the clip. This sits behind the piece, around it.
func around(piece: Piece, light: Texture2D) -> void:
	var r := piece.film_picture()
	position = Vector3(0, -r.get_center().y, -0.02)
	look.set_shader_parameter("from", Vector4(-r.size.x / 2, -r.size.y / 2, r.size.x, r.size.y))
	look.set_shader_parameter("look", light)
